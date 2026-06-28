/*
 * bank_server.c — Central Bank Server
 *
 * OS Concepts Demonstrated:
 *   4.1 Role-Based Auth    : Every request validated against account's stored role
 *   4.2 File Locking       : fcntl(F_SETLKW) on transactions.log  [Lab Ex. 16, 17, 18]
 *   4.3 Concurrency        : pthread_create per ATM client         [Lab Ex. 52b, 58]
 *                            Per-account pthread_mutex_t           [Lab Ex. 49b]
 *   4.4 Data Consistency   : Fine-grained locks prevent race conditions / lost updates
 *   4.5 Socket Programming : socket/bind/listen/accept/send/recv   [Lab Ex. 51, 52]
 *   4.6 IPC – Shared Mem   : shmget/shmat/shmdt/shmctl             [Lab Ex. 47]
 *   4.6 IPC – Pipe         : pipe() + fork() → fraud detector      [Lab Ex. 31, 32]
 *   Signal Handling        : signal(SIGINT) for clean shutdown      [Lab Ex. 59]
 *   Process Mgmt           : fork(), waitpid()                      [Lab Ex. 20, 24]
 *
 * Build  : make
 * Run    : ./bank_server
 *
 * System calls used (all from EGC 301P lab exercises):
 *   File   : open, write, read, close, fcntl
 *   IPC    : pipe, fork, shmget, shmat, shmdt, shmctl
 *   Thread : pthread_create, pthread_detach, pthread_mutex_init,
 *            pthread_mutex_lock, pthread_mutex_unlock
 *   Socket : socket, setsockopt, bind, listen, accept, send, recv
 *   Signal : signal
 *   Process: waitpid, getpid
 */

#include "common.h"

/* ── Global state ────────────────────────────────────────────────────── */
static SharedBank  *g_bank      = NULL;  /* pointer into shared memory    */
static int          g_shmid     = -1;    /* shmget id for cleanup          */
static int          g_pipe_wfd  = -1;    /* write end of fraud pipe        */
static pthread_mutex_t g_pipe_mutex = PTHREAD_MUTEX_INITIALIZER; /* atomic pipe writes */
static pthread_mutex_t g_log_mutex  = PTHREAD_MUTEX_INITIALIZER; /* serialize file ops */

/* ════════════════════════════════════════════════════════════════════════
 * 4.6  IPC – PIPE  →  Fraud Detector
 * Writes a FraudEvent atomically to the pipe.
 * POSIX guarantees writes ≤ PIPE_BUF are atomic, but we add a mutex
 * to be safe across threads.
 * ════════════════════════════════════════════════════════════════════════ */
static void push_fraud_event(const char *acct_id, TxnType txn, double amount) {
    FraudEvent ev;
    memset(&ev, 0, sizeof(ev));
    strncpy(ev.account_id, acct_id, sizeof(ev.account_id)-1);
    ev.txn_type  = txn;
    ev.amount    = amount;
    ev.timestamp = time(NULL);

    pthread_mutex_lock(&g_pipe_mutex);
    if (g_pipe_wfd >= 0)
        write(g_pipe_wfd, &ev, sizeof(ev));
    pthread_mutex_unlock(&g_pipe_mutex);
}

/* ════════════════════════════════════════════════════════════════════════
 * 4.2  FILE LOCKING  —  Append a line to transactions.log
 * Uses fcntl(F_SETLKW) to acquire an exclusive write-lock so that
 * concurrent threads/processes cannot interleave log entries.
 * ════════════════════════════════════════════════════════════════════════ */
static void log_transaction(const char *acct_id, const char *txn,
                             double amount, int success, double new_bal) {
    time_t now = time(NULL);
    char ts[32];
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", localtime(&now));

    char line[256];
    snprintf(line, sizeof(line),
             "[%s] %-16s %-14s %10.2f  %s  BAL=%.2f\n",
             ts, acct_id, txn, amount,
             success ? "OK  " : "FAIL", new_bal);

    pthread_mutex_lock(&g_log_mutex);

    /* open in append mode each time so offset is always at end */
    int fd = open(TXN_LOG, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        /* Acquire exclusive fcntl write-lock (blocks if another process holds it) */
        struct flock fl;
        memset(&fl, 0, sizeof(fl));
        fl.l_type   = F_WRLCK;
        fl.l_whence = SEEK_SET;
        fl.l_start  = 0;
        fl.l_len    = 0;   /* lock entire file */
        fcntl(fd, F_SETLKW, &fl);

        write(fd, line, strlen(line));

        /* Release fcntl lock */
        fl.l_type = F_UNLCK;
        fcntl(fd, F_SETLK, &fl);
        close(fd);
    }

    pthread_mutex_unlock(&g_log_mutex);
}

/* ── Helper: find account index by id (-1 if not found) ─────────────── */
static int find_account(const char *id) {
    for (int i = 0; i < g_bank->count; i++)
        if (g_bank->accounts[i].active &&
            strcmp(g_bank->accounts[i].account_id, id) == 0)
            return i;
    return -1;
}

/* ── Helper: send a simple failure response ──────────────────────────── */
static void send_fail(int cfd, const char *msg) {
    Response r;
    memset(&r, 0, sizeof(r));
    r.success = 0;
    strncpy(r.message, msg, sizeof(r.message)-1);
    send_all(cfd, &r, sizeof(r));
}

/* ════════════════════════════════════════════════════════════════════════
 * 4.1 / 4.3 / 4.4  REQUEST HANDLER (runs in its own pthread)
 *
 * Auth model:
 *   CUSTOMER   : req.account_id + req.pin = their own account
 *   TELLER     : req.account_id + req.pin = teller's own account (auth)
 *                req.target_id            = customer account to operate on
 *                req.new_pin              = from-account for TRANSFER
 *   ADMIN      : same as TELLER (full access)
 * ════════════════════════════════════════════════════════════════════════ */
typedef struct { int cfd; } ClientArgs;

static void *handle_client(void *arg) {
    int cfd = ((ClientArgs *)arg)->cfd;
    free(arg);

    Request  req;
    Response res;

    while (1) {
        memset(&req, 0, sizeof(req));
        memset(&res, 0, sizeof(res));

        if (recv_all(cfd, &req, sizeof(req)) < 0)
            break;

        if (req.txn_type == TXN_LOGOUT) {
            res.success = 1;
            strcpy(res.message, "Goodbye!");
            send_all(cfd, &res, sizeof(res));
            break;
        }

        /* ── 4.1 Authenticate the requester ─────────────────────────── */
        int req_idx = find_account(req.account_id);
        if (req_idx < 0) { send_fail(cfd, "Account not found."); continue; }
        Account *requester = &g_bank->accounts[req_idx];

        if (strcmp(requester->pin, req.pin) != 0) {
            send_fail(cfd, "Invalid PIN.");
            log_transaction(req.account_id, txn_str(req.txn_type), req.amount, 0, 0.0);
            continue;
        }
        if (requester->role != req.role) {
            send_fail(cfd, "Role mismatch — unauthorized.");
            continue;
        }
        if (!is_allowed(req.role, req.txn_type)) {
            send_fail(cfd, "Permission denied for your role.");
            continue;
        }

        /* ── Determine SUBJECT account ──────────────────────────────────
         * For BALANCE / WITHDRAW / DEPOSIT:
         *   CUSTOMER          → subject = requester's own account
         *   TELLER / ADMIN    → subject = req.target_id (customer account)
         * All other txn types handle subject selection themselves below.
         * ────────────────────────────────────────────────────────────── */
        Account *subject  = requester;
        int      subj_idx = req_idx;

        if ((req.role == ROLE_TELLER || req.role == ROLE_ADMIN) &&
             req.target_id[0] &&
            (req.txn_type == TXN_BALANCE  ||
             req.txn_type == TXN_WITHDRAW ||
             req.txn_type == TXN_DEPOSIT)) {
            subj_idx = find_account(req.target_id);
            if (subj_idx < 0) {
                send_fail(cfd, "Target account not found.");
                continue;
            }
            subject = &g_bank->accounts[subj_idx];
        }

        res.success = 1;

        switch (req.txn_type) {

        /* ── BALANCE ─────────────────────────────────────────────────── */
        case TXN_BALANCE:
            pthread_mutex_lock(&subject->lock);
            res.balance = subject->balance;
            pthread_mutex_unlock(&subject->lock);
            snprintf(res.message, sizeof(res.message),
                     "Balance for %s (%s): $%.2f",
                     subject->holder_name, subject->account_id, res.balance);
            break;

        /* ── WITHDRAW ────────────────────────────────────────────────── */
        case TXN_WITHDRAW:
            pthread_mutex_lock(&subject->lock);
            if (req.amount <= 0) {
                res.success = 0;
                strcpy(res.message, "Amount must be positive.");
            } else if (subject->balance < req.amount) {
                res.success = 0;
                snprintf(res.message, sizeof(res.message),
                         "Insufficient funds. Balance: $%.2f", subject->balance);
            } else {
                subject->balance -= req.amount;
                res.balance       = subject->balance;
                snprintf(res.message, sizeof(res.message),
                         "Withdrew $%.2f from %s. New balance: $%.2f",
                         req.amount, subject->account_id, subject->balance);
            }
            pthread_mutex_unlock(&subject->lock);
            break;

        /* ── DEPOSIT ─────────────────────────────────────────────────── */
        case TXN_DEPOSIT:
            pthread_mutex_lock(&subject->lock);
            if (req.amount <= 0) {
                res.success = 0;
                strcpy(res.message, "Amount must be positive.");
            } else {
                subject->balance += req.amount;
                res.balance       = subject->balance;
                snprintf(res.message, sizeof(res.message),
                         "Deposited $%.2f into %s. New balance: $%.2f",
                         req.amount, subject->account_id, subject->balance);
            }
            pthread_mutex_unlock(&subject->lock);
            break;

        /* ── TRANSFER ────────────────────────────────────────────────── */
        case TXN_TRANSFER: {
            /*
             * CUSTOMER  : from = requester, to = req.target_id
             * TELLER    : from = req.new_pin (reused as from_account_id,
             *             ≤7 chars fits in 8-byte field), to = req.target_id
             */
            int from_idx, to_idx;
            if (req.role == ROLE_CUSTOMER) {
                from_idx = req_idx;
            } else {
                from_idx = find_account(req.new_pin); /* new_pin = from_id */
                if (from_idx < 0) {
                    res.success = 0; strcpy(res.message, "Source account not found."); break;
                }
            }
            to_idx = find_account(req.target_id);
            if (to_idx < 0) {
                res.success = 0; strcpy(res.message, "Destination account not found."); break;
            }
            if (from_idx == to_idx) {
                res.success = 0; strcpy(res.message, "Cannot transfer to same account."); break;
            }
            /* Deadlock-safe: lock lower index first (Lab Ex. 50 — deadlock awareness) */
            int first  = (from_idx < to_idx) ? from_idx : to_idx;
            int second = (from_idx < to_idx) ? to_idx   : from_idx;
            pthread_mutex_lock(&g_bank->accounts[first].lock);
            pthread_mutex_lock(&g_bank->accounts[second].lock);

            Account *fa = &g_bank->accounts[from_idx];
            Account *ta = &g_bank->accounts[to_idx];

            if (req.amount <= 0) {
                res.success = 0; strcpy(res.message, "Amount must be positive.");
            } else if (fa->balance < req.amount) {
                res.success = 0;
                snprintf(res.message, sizeof(res.message),
                         "Insufficient funds in %s. Balance: $%.2f",
                         fa->account_id, fa->balance);
            } else {
                fa->balance -= req.amount;
                ta->balance += req.amount;
                res.balance  = fa->balance;
                snprintf(res.message, sizeof(res.message),
                         "Transferred $%.2f from %s to %s. %s balance: $%.2f",
                         req.amount, fa->account_id, ta->account_id,
                         fa->account_id, fa->balance);
            }
            pthread_mutex_unlock(&g_bank->accounts[second].lock);
            pthread_mutex_unlock(&g_bank->accounts[first].lock);
            break;
        }

        /* ── OPEN ACCOUNT ────────────────────────────────────────────── */
        case TXN_OPEN_ACCT: {
            pthread_mutex_lock(&g_bank->global_lock);
            if (g_bank->count >= MAX_ACCOUNTS) {
                res.success = 0; strcpy(res.message, "Max accounts reached.");
            } else if (find_account(req.target_id) >= 0) {
                res.success = 0; strcpy(res.message, "Account ID already exists.");
            } else {
                Account *na = &g_bank->accounts[g_bank->count];
                memset(na, 0, sizeof(*na));
                strncpy(na->account_id,  req.target_id, sizeof(na->account_id)-1);
                strncpy(na->holder_name, req.target_id, sizeof(na->holder_name)-1);
                strncpy(na->pin, req.new_pin[0] ? req.new_pin : "0000", sizeof(na->pin)-1);
                na->role    = ROLE_CUSTOMER;
                na->balance = req.initial_balance;
                na->active  = 1;
                pthread_mutex_init(&na->lock, NULL);
                g_bank->count++;
                snprintf(res.message, sizeof(res.message),
                         "Account %s opened with balance $%.2f.",
                         req.target_id, req.initial_balance);
            }
            pthread_mutex_unlock(&g_bank->global_lock);
            break;
        }

        /* ── CLOSE ACCOUNT ───────────────────────────────────────────── */
        case TXN_CLOSE_ACCT: {
            if (!req.target_id[0]) {
                res.success = 0; strcpy(res.message, "No target account specified."); break;
            }
            int cidx = find_account(req.target_id);
            if (cidx < 0) {
                res.success = 0; strcpy(res.message, "Account not found."); break;
            }
            if (cidx == req_idx) {
                res.success = 0; strcpy(res.message, "Cannot close your own account."); break;
            }
            pthread_mutex_lock(&g_bank->accounts[cidx].lock);
            g_bank->accounts[cidx].active = 0;
            pthread_mutex_unlock(&g_bank->accounts[cidx].lock);
            snprintf(res.message, sizeof(res.message), "Account %s closed.", req.target_id);
            break;
        }

        /* ── VIEW TRANSACTION LOG (admin only) ───────────────────────── */
        case TXN_VIEW_LOG: {
            int fd = open(TXN_LOG, O_RDONLY);
            if (fd < 0) { strcpy(res.message, "(log is empty)"); }
            else {
                ssize_t n = read(fd, res.message, sizeof(res.message)-1);
                if (n < 0) n = 0;
                res.message[n] = '\0';
                close(fd);
            }
            break;
        }

        /* ── VIEW FRAUD ALERTS (admin only) ──────────────────────────── */
        case TXN_VIEW_FRAUD: {
            int fd = open(FRAUD_LOG, O_RDONLY);
            if (fd < 0) { strcpy(res.message, "(no fraud alerts yet)"); }
            else {
                ssize_t n = read(fd, res.message, sizeof(res.message)-1);
                if (n < 0) n = 0;
                res.message[n] = '\0';
                close(fd);
            }
            break;
        }

        /* ── LIST ALL ACCOUNTS (admin only) ──────────────────────────── */
        case TXN_LIST_ACCTS: {
            char *p   = res.message;
            int   rem = sizeof(res.message) - 1;
            for (int i = 0; i < g_bank->count && rem > 0; i++) {
                Account *a = &g_bank->accounts[i];
                if (!a->active) continue;
                int written = snprintf(p, rem,
                    "%-10s %-30s %-10s $%10.2f\n",
                    a->account_id, a->holder_name,
                    role_str(a->role), a->balance);
                p   += written;
                rem -= written;
            }
            if (p == res.message) strcpy(res.message, "(no accounts)");
            break;
        }

        default:
            res.success = 0;
            strcpy(res.message, "Unknown transaction type.");
        }

        /* ── 4.2  File lock + log ───────────────────────────────────── */
        log_transaction(req.account_id, txn_str(req.txn_type),
                        req.amount, res.success, res.balance);

        /* ── 4.6  Pipe IPC → fraud detector ─────────────────────────── */
        if (res.success)
            push_fraud_event(req.account_id, req.txn_type, req.amount);

        send_all(cfd, &res, sizeof(res));
    }

    close(cfd);
    return NULL;
}

/* ════════════════════════════════════════════════════════════════════════
 * 4.6  IPC – PIPE — Fraud Detector (runs in forked child process)
 * Reads FraudEvent structs from the read-end of the pipe and applies
 * heuristic rules to detect suspicious patterns.
 * ════════════════════════════════════════════════════════════════════════ */
static void run_fraud_detector(int rfd) {
    printf("[FraudDetector] PID=%d started, listening on pipe...\n", getpid());
    fflush(stdout);

    /* Per-account withdrawal window: circular buffer of timestamps */
    typedef struct { char id[16]; time_t ts[10]; int n; } AcctWindow;
    AcctWindow windows[MAX_ACCOUNTS];
    int        win_count = 0;
    memset(windows, 0, sizeof(windows));

    FraudEvent ev;
    while (read(rfd, &ev, sizeof(ev)) == sizeof(ev)) {
        time_t now = ev.timestamp;

        /* Find or create window for this account */
        AcctWindow *w = NULL;
        for (int i = 0; i < win_count; i++)
            if (strcmp(windows[i].id, ev.account_id) == 0) { w=&windows[i]; break; }
        if (!w && win_count < MAX_ACCOUNTS) {
            w = &windows[win_count++];
            strncpy(w->id, ev.account_id, sizeof(w->id)-1);
        }

        char alert[256] = {0};

        /* Rule 1: single large withdrawal */
        if (ev.txn_type == TXN_WITHDRAW && ev.amount >= FRAUD_LARGE_AMOUNT) {
            snprintf(alert, sizeof(alert),
                     "LARGE_WITHDRAWAL: %s withdrew $%.2f",
                     ev.account_id, ev.amount);
        }

        /* Rule 2: rapid successive withdrawals */
        if (ev.txn_type == TXN_WITHDRAW && w) {
            /* slide window — drop entries older than FRAUD_RAPID_SECS */
            int recent = 0;
            for (int i = 0; i < w->n; i++)
                if (now - w->ts[i] <= FRAUD_RAPID_SECS)
                    w->ts[recent++] = w->ts[i];
            w->n = recent;

            /* add current */
            if (w->n < 10) w->ts[w->n++] = now;

            if (w->n > FRAUD_RAPID_COUNT)
                snprintf(alert, sizeof(alert),
                         "RAPID_WITHDRAWALS: %s made %d withdrawals in %ds",
                         ev.account_id, w->n, FRAUD_RAPID_SECS);
        }

        if (alert[0]) {
            char ts[32];
            strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", localtime(&now));

            /* Write alert to fraud_alerts.log */
            int fd = open(FRAUD_LOG, O_WRONLY|O_CREAT|O_APPEND, 0644);
            if (fd >= 0) {
                char line[300];
                snprintf(line, sizeof(line), "[%s] *** FRAUD ALERT *** %s\n", ts, alert);
                write(fd, line, strlen(line));
                close(fd);
                printf("[FraudDetector] %s\n", line);
                fflush(stdout);
            }
        }
    }
    close(rfd);
    printf("[FraudDetector] Pipe closed, exiting.\n");
}

/* ════════════════════════════════════════════════════════════════════════
 * Seed data — hardcoded accounts loaded into shared memory at startup
 * ════════════════════════════════════════════════════════════════════════ */
static void seed_accounts(SharedBank *bank) {
    static const struct { const char *id,*name,*pin; Role role; double bal; } S[] = {
        {"ACC001","Alice Johnson","1111",ROLE_CUSTOMER, 2500.00},
        {"ACC002","Bob Smith",   "2222",ROLE_CUSTOMER,  800.00},
        {"ACC003","Carol Davis", "3333",ROLE_CUSTOMER,15000.00},
        {"ACC004","Dave Wilson", "4444",ROLE_CUSTOMER,  600.00},
        {"TEL001","Eve Martinez","5555",ROLE_TELLER,      0.00},
        {"TEL002","Frank Lee",   "6666",ROLE_TELLER,      0.00},
        {"ADM001","Grace Kim",   "9999",ROLE_ADMIN,       0.00},
    };
    int n = sizeof(S)/sizeof(S[0]);

    /* Lab Ex. 49b — pthread_mutex_init (plain, no special attributes) */
    pthread_mutex_init(&bank->global_lock, NULL);

    for (int i = 0; i < n; i++) {
        Account *a = &bank->accounts[i];
        memset(a, 0, sizeof(*a));
        strncpy(a->account_id,  S[i].id,   sizeof(a->account_id)-1);
        strncpy(a->holder_name, S[i].name,  sizeof(a->holder_name)-1);
        strncpy(a->pin,         S[i].pin,   sizeof(a->pin)-1);
        a->role    = S[i].role;
        a->balance = S[i].bal;
        a->active  = 1;
        pthread_mutex_init(&a->lock, NULL);  /* per-account mutex — Lab Ex. 49b */
    }
    bank->count = n;
}

/* ── Cleanup on SIGINT ───────────────────────────────────────────────── */
static void cleanup(int sig) {
    (void)sig;
    printf("\n[Server] Shutting down...\n");
    if (g_bank)  shmdt(g_bank);
    if (g_shmid >= 0) shmctl(g_shmid, IPC_RMID, NULL);
    if (g_pipe_wfd >= 0) close(g_pipe_wfd);
    exit(0);
}

/* ════════════════════════════════════════════════════════════════════════
 *  MAIN
 * ════════════════════════════════════════════════════════════════════════ */
int main(void) {
    printf("╔══════════════════════════════════════════════╗\n");
    printf("║     SIMULATED ATM NETWORK — BANK SERVER     ║\n");
    printf("╚══════════════════════════════════════════════╝\n\n");

    signal(SIGINT, cleanup);
    signal(SIGPIPE, SIG_IGN);   /* ignore broken pipe from closed clients */

    /* ── 4.6  Shared Memory: allocate + attach ──────────────────────── */
    g_shmid = shmget(SHM_KEY, sizeof(SharedBank), IPC_CREAT | IPC_EXCL | 0666);
    if (g_shmid < 0) {
        /* stale segment from previous run — remove and recreate */
        g_shmid = shmget(SHM_KEY, sizeof(SharedBank), 0666);
        if (g_shmid >= 0) shmctl(g_shmid, IPC_RMID, NULL);
        g_shmid = shmget(SHM_KEY, sizeof(SharedBank), IPC_CREAT | 0666);
    }
    if (g_shmid < 0) { perror("shmget"); exit(1); }

    g_bank = (SharedBank *)shmat(g_shmid, NULL, 0);
    if (g_bank == (SharedBank *)-1) { perror("shmat"); exit(1); }

    memset(g_bank, 0, sizeof(SharedBank));
    seed_accounts(g_bank);
    printf("[Server] Shared memory created (shmid=%d) — %d accounts loaded.\n",
           g_shmid, g_bank->count);

    /* ── 4.6  Pipe: create + fork fraud detector ────────────────────── */
    int pipe_fd[2];
    if (pipe(pipe_fd) < 0) { perror("pipe"); exit(1); }

    pid_t fpid = fork();
    if (fpid < 0) { perror("fork"); exit(1); }
    if (fpid == 0) {
        /* Child: fraud detector */
        close(pipe_fd[1]);          /* close write end */
        run_fraud_detector(pipe_fd[0]);
        exit(0);
    }
    /* Parent: bank server */
    close(pipe_fd[0]);              /* close read end */
    g_pipe_wfd = pipe_fd[1];
    printf("[Server] Fraud detector forked (pid=%d).\n", fpid);

    /* ── 4.5  Socket: bind + listen ─────────────────────────────────── */
    int sfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sfd < 0) { perror("socket"); exit(1); }

    int opt = 1;
    setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port        = htons(SERVER_PORT);

    if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind"); exit(1);
    }
    if (listen(sfd, MAX_BACKLOG) < 0) { perror("listen"); exit(1); }

    printf("[Server] Listening on %s:%d — press Ctrl+C to stop.\n\n",
           SERVER_HOST, SERVER_PORT);

    /* ── 4.3  Accept loop: one thread per ATM connection ────────────── */
    while (1) {
        struct sockaddr_in cli_addr;
        socklen_t cli_len = sizeof(cli_addr);
        int cfd = accept(sfd, (struct sockaddr *)&cli_addr, &cli_len);
        if (cfd < 0) { perror("accept"); continue; }

        printf("[Server] ATM connected from %s:%d\n",
               inet_ntoa(cli_addr.sin_addr), ntohs(cli_addr.sin_port));

        ClientArgs *args = malloc(sizeof(ClientArgs));
        args->cfd = cfd;

        /* Lab Ex. 52b — pthread_create for concurrent server */
        pthread_t tid;
        pthread_create(&tid, NULL, handle_client, args);
        /* Lab Ex. 58  — pthread_detach so we don't need to join */
        pthread_detach(tid);
    }

    close(sfd);
    cleanup(0);
    return 0;
}
