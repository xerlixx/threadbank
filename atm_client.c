/*
 * atm_client.c — Interactive ATM Terminal (Client Process)
 *
 * OS Concepts Demonstrated:
 *   4.1 Role-Based Auth    : Server-confirmed role drives the displayed menu
 *   4.5 Socket Programming : socket/connect/send/recv (TCP)         [Lab Ex. 51]
 *
 * System calls used (all from EGC 301P lab exercises):
 *   Socket : socket, connect, send, recv, close
 *   Other  : read (stdin via fgets), write (stdout via printf)
 *            inet_addr, htons, AF_INET, SOCK_STREAM
 *
 * Build : make
 * Run   : ./atm_client   (run multiple copies simultaneously to demo concurrency)
 */

#include "common.h"

/* ── Terminal helpers ────────────────────────────────────────────────── */
static void clear_screen(void) { printf("\033[2J\033[H"); }
static void print_line(void)   { printf("──────────────────────────────────────────────────\n"); }

static void banner(void) {
    clear_screen();
    printf("╔══════════════════════════════════════════════════╗\n");
    printf("║           SIMULATED ATM NETWORK                  ║\n");
    printf("║        First National Bank of OS Lab             ║\n");
    printf("╚══════════════════════════════════════════════════╝\n\n");
}

/* Read a line from stdin safely */
static void read_line(char *buf, int size) {
    if (!fgets(buf, size, stdin)) buf[0] = '\0';
    buf[strcspn(buf, "\n")] = '\0';
}

/* ── Send request and receive response ───────────────────────────────── */
static int transact(int sfd, Request *req, Response *res) {
    if (send_all(sfd, req, sizeof(*req)) < 0) return -1;
    if (recv_all(sfd, res, sizeof(*res)) < 0) return -1;
    return 0;
}

/* ── Print result box ────────────────────────────────────────────────── */
static void print_result(const Response *res) {
    print_line();
    if (res->success)
        printf("  ✓  %s\n", res->message);
    else
        printf("  ✗  %s\n", res->message);
    if (res->balance > 0)
        printf("     Current Balance: $%.2f\n", res->balance);
    print_line();
}

/* ════════════════════════════════════════════════════════════════════════
 *  CUSTOMER MENU
 * ════════════════════════════════════════════════════════════════════════ */
static void customer_menu(int sfd, const char *acct_id, const char *pin, Role role) {
    char input[64];
    Request req;
    Response res;

    while (1) {
        printf("\n  Account : %s\n", acct_id);
        printf("  Role    : %s\n\n", role_str(role));
        printf("  [1] Check Balance\n");
        printf("  [2] Withdraw\n");
        printf("  [3] Deposit\n");
        printf("  [4] Transfer Funds\n");
        printf("  [7] View Transaction Log (Demo Auth Reject)\n");
        printf("  [0] Logout\n\n");
        printf("  Choice: ");
        read_line(input, sizeof(input));

        memset(&req, 0, sizeof(req));
        strncpy(req.account_id, acct_id, sizeof(req.account_id)-1);
        strncpy(req.pin,        pin,     sizeof(req.pin)-1);
        req.role = role;

        if (strcmp(input,"1")==0) {
            req.txn_type = TXN_BALANCE;
            transact(sfd, &req, &res);
            print_result(&res);

        } else if (strcmp(input,"2")==0) {
            printf("  Withdraw amount: $");
            read_line(input, sizeof(input));
            req.txn_type = TXN_WITHDRAW;
            req.amount   = atof(input);
            transact(sfd, &req, &res);
            print_result(&res);

        } else if (strcmp(input,"3")==0) {
            printf("  Deposit amount: $");
            read_line(input, sizeof(input));
            req.txn_type = TXN_DEPOSIT;
            req.amount   = atof(input);
            transact(sfd, &req, &res);
            print_result(&res);

        } else if (strcmp(input,"4")==0) {
            printf("  To Account ID  : ");
            read_line(input, sizeof(input));
            strncpy(req.target_id, input, sizeof(req.target_id)-1);
            printf("  Amount         : $");
            read_line(input, sizeof(input));
            req.txn_type = TXN_TRANSFER;
            req.amount   = atof(input);
            transact(sfd, &req, &res);
            print_result(&res);

        } else if (strcmp(input,"7")==0) {
            req.txn_type = TXN_VIEW_LOG;
            transact(sfd, &req, &res);
            print_result(&res);
            if (res.success) printf("\n%s\n", res.message);

        } else if (strcmp(input,"0")==0) {
            break;
        } else {
            printf("  Invalid choice.\n");
        }
    }
}

/* ════════════════════════════════════════════════════════════════════════
 *  TELLER MENU
 * ════════════════════════════════════════════════════════════════════════ */
static void teller_menu(int sfd, const char *acct_id, const char *pin, Role role) {
    char input[64];
    char target[16];
    Request req;
    Response res;

    while (1) {
        printf("\n  Teller Account : %s\n\n", acct_id);
        printf("  [1] Check Balance (any account)\n");
        printf("  [2] Withdraw\n");
        printf("  [3] Deposit\n");
        printf("  [4] Transfer\n");
        printf("  [5] Open New Account\n");
        printf("  [6] Close Account\n");
        printf("  [0] Logout\n\n");
        printf("  Choice: ");
        read_line(input, sizeof(input));

        memset(&req, 0, sizeof(req));
        req.role = role;

        /* For teller ops on other accounts we use target_id as the subject */
        if (strcmp(input,"1")==0) {
            printf("  Account ID to query: ");
            read_line(target, sizeof(target));
            /* Teller uses their own credentials but queries another account */
            strncpy(req.account_id, target, sizeof(req.account_id)-1);
            strncpy(req.pin, pin, sizeof(req.pin)-1);
            req.txn_type = TXN_BALANCE;
            transact(sfd, &req, &res);
            print_result(&res);

        } else if (strcmp(input,"2")==0) {
            printf("  Account to withdraw from: ");
            read_line(target, sizeof(target));
            strncpy(req.account_id, target, sizeof(req.account_id)-1);
            strncpy(req.pin, pin, sizeof(req.pin)-1);
            printf("  Amount: $");
            read_line(input, sizeof(input));
            req.txn_type = TXN_WITHDRAW;
            req.amount   = atof(input);
            transact(sfd, &req, &res);
            print_result(&res);

        } else if (strcmp(input,"3")==0) {
            printf("  Account to deposit into: ");
            read_line(target, sizeof(target));
            strncpy(req.account_id, target, sizeof(req.account_id)-1);
            strncpy(req.pin, pin, sizeof(req.pin)-1);
            printf("  Amount: $");
            read_line(input, sizeof(input));
            req.txn_type = TXN_DEPOSIT;
            req.amount   = atof(input);
            transact(sfd, &req, &res);
            print_result(&res);

        } else if (strcmp(input,"4")==0) {
            printf("  From Account ID: ");
            read_line(target, sizeof(target));
            strncpy(req.account_id, target, sizeof(req.account_id)-1);
            strncpy(req.pin, pin, sizeof(req.pin)-1);
            printf("  To Account ID  : ");
            read_line(input, sizeof(input));
            strncpy(req.target_id, input, sizeof(req.target_id)-1);
            printf("  Amount         : $");
            read_line(input, sizeof(input));
            req.txn_type = TXN_TRANSFER;
            req.amount   = atof(input);
            transact(sfd, &req, &res);
            print_result(&res);

        } else if (strcmp(input,"5")==0) {
            printf("  New Account ID     : ");
            read_line(target, sizeof(target));
            printf("  Initial PIN        : ");
            char newpin[8];
            read_line(newpin, sizeof(newpin));
            printf("  Initial Balance $  : ");
            char balbuf[32];
            read_line(balbuf, sizeof(balbuf));
            strncpy(req.account_id, acct_id, sizeof(req.account_id)-1);
            strncpy(req.pin,        pin,     sizeof(req.pin)-1);
            strncpy(req.target_id,  target,  sizeof(req.target_id)-1);
            strncpy(req.new_pin,    newpin,  sizeof(req.new_pin)-1);
            req.initial_balance = atof(balbuf);
            req.txn_type = TXN_OPEN_ACCT;
            transact(sfd, &req, &res);
            print_result(&res);

        } else if (strcmp(input,"6")==0) {
            printf("  Account to close: ");
            read_line(target, sizeof(target));
            strncpy(req.account_id, acct_id,  sizeof(req.account_id)-1);
            strncpy(req.pin,        pin,      sizeof(req.pin)-1);
            strncpy(req.target_id,  target,   sizeof(req.target_id)-1);
            req.txn_type = TXN_CLOSE_ACCT;
            transact(sfd, &req, &res);
            print_result(&res);

        } else if (strcmp(input,"0")==0) {
            break;
        } else {
            printf("  Invalid choice.\n");
        }
    }
}

/* ════════════════════════════════════════════════════════════════════════
 *  ADMIN MENU
 * ════════════════════════════════════════════════════════════════════════ */
static void admin_menu(int sfd, const char *acct_id, const char *pin, Role role) {
    char input[64];
    Request req;
    Response res;

    while (1) {
        printf("\n  Admin Account : %s\n\n", acct_id);
        printf("  [1] List All Accounts\n");
        printf("  [2] View Transaction Log\n");
        printf("  [3] View Fraud Alerts\n");
        printf("  [4] Check Any Balance\n");
        printf("  [0] Logout\n\n");
        printf("  Choice: ");
        read_line(input, sizeof(input));

        memset(&req, 0, sizeof(req));
        strncpy(req.account_id, acct_id, sizeof(req.account_id)-1);
        strncpy(req.pin,        pin,     sizeof(req.pin)-1);
        req.role = role;

        if (strcmp(input,"1")==0) {
            req.txn_type = TXN_LIST_ACCTS;
            transact(sfd, &req, &res);
            print_line();
            printf("  %-10s %-30s %-10s %12s\n","Account","Name","Role","Balance");
            print_line();
            printf("%s\n", res.message);

        } else if (strcmp(input,"2")==0) {
            req.txn_type = TXN_VIEW_LOG;
            transact(sfd, &req, &res);
            print_line();
            printf("  TRANSACTION LOG:\n");
            print_line();
            printf("%s\n", res.message);

        } else if (strcmp(input,"3")==0) {
            req.txn_type = TXN_VIEW_FRAUD;
            transact(sfd, &req, &res);
            print_line();
            printf("  FRAUD ALERTS:\n");
            print_line();
            printf("%s\n", res.message);

        } else if (strcmp(input,"4")==0) {
            printf("  Account ID: ");
            read_line(input, sizeof(input));
            strncpy(req.account_id, input, sizeof(req.account_id)-1);
            req.txn_type = TXN_BALANCE;
            transact(sfd, &req, &res);
            print_result(&res);

        } else if (strcmp(input,"0")==0) {
            break;
        } else {
            printf("  Invalid choice.\n");
        }
    }
}

/* ════════════════════════════════════════════════════════════════════════
 *  MAIN
 * ════════════════════════════════════════════════════════════════════════ */
int main(void) {
    banner();

    /* ── 4.5  Connect to Bank Server via TCP socket ─────────────────── */
    int sfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sfd < 0) { perror("socket"); exit(1); }

    struct sockaddr_in srv;
    memset(&srv, 0, sizeof(srv));
    srv.sin_family = AF_INET;
    srv.sin_port   = htons(SERVER_PORT);
    inet_pton(AF_INET, SERVER_HOST, &srv.sin_addr);

    if (connect(sfd, (struct sockaddr *)&srv, sizeof(srv)) < 0) {
        perror("connect — is bank_server running?");
        exit(1);
    }
    printf("  Connected to Bank Server at %s:%d\n\n", SERVER_HOST, SERVER_PORT);

    /* ── Login prompt ────────────────────────────────────────────────── */
    char acct_id[16], pin[8];
    printf("  Account ID : ");
    read_line(acct_id, sizeof(acct_id));
    printf("  PIN        : ");
    read_line(pin, sizeof(pin));

    /* Send a BALANCE probe to authenticate and discover role */
    Request  probe; memset(&probe, 0, sizeof(probe));
    Response pres;  memset(&pres,  0, sizeof(pres));
    strncpy(probe.account_id, acct_id, sizeof(probe.account_id)-1);
    strncpy(probe.pin,        pin,     sizeof(probe.pin)-1);

    /* Try each role until server accepts (server validates role vs DB) */
    Role confirmed_role = ROLE_CUSTOMER;
    int  authenticated  = 0;
    for (int r = ROLE_ADMIN; r >= ROLE_CUSTOMER; r--) {
        probe.role     = (Role)r;
        probe.txn_type = TXN_BALANCE;
        if (transact(sfd, &probe, &pres) < 0) break;
        if (pres.success) {
            confirmed_role = (Role)r;
            authenticated  = 1;
            break;
        }
    }

    if (!authenticated) {
        printf("\n  ✗ Login failed: %s\n", pres.message);
        close(sfd);
        return 1;
    }

    printf("\n  ✓ Welcome! Logged in as %s  |  Role: %s\n",
           acct_id, role_str(confirmed_role));
    print_result(&pres);

    /* ── 4.1  Role-based menu ────────────────────────────────────────── */
    switch (confirmed_role) {
        case ROLE_ADMIN:    admin_menu   (sfd, acct_id, pin, confirmed_role); break;
        case ROLE_TELLER:   teller_menu  (sfd, acct_id, pin, confirmed_role); break;
        default:            customer_menu(sfd, acct_id, pin, confirmed_role); break;
    }

    /* Logout */
    Request lreq; memset(&lreq,0,sizeof(lreq));
    Response lres; memset(&lres,0,sizeof(lres));
    strncpy(lreq.account_id, acct_id, sizeof(lreq.account_id)-1);
    strncpy(lreq.pin, pin, sizeof(lreq.pin)-1);
    lreq.role = confirmed_role;
    lreq.txn_type = TXN_LOGOUT;
    transact(sfd, &lreq, &lres);

    close(sfd);
    printf("\n  Session ended. Goodbye!\n\n");
    return 0;
}
