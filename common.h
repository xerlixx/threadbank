/*
 * common.h — Shared types, structs, constants, and inline helpers
 *
 * OS Concepts covered here:
 *   4.1 Role-Based Auth  : Role enum + is_allowed()
 *   4.3 Concurrency      : pthread_mutex_t embedded per-account in shared memory
 *   4.4 Data Consistency : SharedBank struct layout in shared memory
 *   4.5 Sockets          : Request / Response structs sent over TCP
 *   4.6 IPC              : FraudEvent struct sent over pipe
 */

#ifndef COMMON_H
#define COMMON_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <signal.h>

/* ── Network ─────────────────────────────────────────────────────────── */
#define SERVER_PORT       9999
#define SERVER_HOST       "127.0.0.1"
#define MAX_BACKLOG       10

/* ── Shared Memory ───────────────────────────────────────────────────── */
#define SHM_KEY           0x41544D01   /* "ATM\x01" */
#define MAX_ACCOUNTS      32

/* ── Log files ───────────────────────────────────────────────────────── */
#define TXN_LOG           "transactions.log"
#define FRAUD_LOG         "fraud_alerts.log"

/* ── Fraud thresholds ────────────────────────────────────────────────── */
#define FRAUD_RAPID_COUNT  3
#define FRAUD_RAPID_SECS   60
#define FRAUD_LARGE_AMOUNT 5000.0

/* ════════════════════════════════════════════════════════════════════════
 * 4.1  ROLE-BASED AUTHORIZATION
 * ════════════════════════════════════════════════════════════════════════ */
typedef enum {
    ROLE_CUSTOMER = 0,
    ROLE_TELLER   = 1,
    ROLE_ADMIN    = 2
} Role;

static inline const char *role_str(Role r) {
    switch (r) {
        case ROLE_TELLER:   return "Teller";
        case ROLE_ADMIN:    return "Admin";
        default:            return "Customer";
    }
}

/* Transaction types */
typedef enum {
    TXN_BALANCE     = 0,
    TXN_WITHDRAW    = 1,
    TXN_DEPOSIT     = 2,
    TXN_TRANSFER    = 3,
    TXN_OPEN_ACCT   = 4,
    TXN_CLOSE_ACCT  = 5,
    TXN_VIEW_LOG    = 6,
    TXN_VIEW_FRAUD  = 7,
    TXN_LIST_ACCTS  = 8,
    TXN_LOGOUT      = 9
} TxnType;

static inline const char *txn_str(TxnType t) {
    static const char *n[] = {
        "BALANCE","WITHDRAW","DEPOSIT","TRANSFER",
        "OPEN_ACCOUNT","CLOSE_ACCOUNT","VIEW_LOG",
        "VIEW_FRAUD","LIST_ACCOUNTS","LOGOUT"
    };
    return (t >= 0 && t <= TXN_LOGOUT) ? n[t] : "UNKNOWN";
}

/* Permission matrix — server enforces this on every request */
static inline int is_allowed(Role role, TxnType txn) {
    if (role == ROLE_ADMIN)  return 1;   /* admin can do anything */
    if (role == ROLE_TELLER) return (txn <= TXN_CLOSE_ACCT);
    /* CUSTOMER */           return (txn == TXN_BALANCE  ||
                                     txn == TXN_WITHDRAW ||
                                     txn == TXN_DEPOSIT  ||
                                     txn == TXN_TRANSFER);
}

/* ════════════════════════════════════════════════════════════════════════
 * 4.4  DATA CONSISTENCY — Account in Shared Memory
 * Each account carries its own mutex so fine-grained locking is possible,
 * preventing race conditions and lost updates on concurrent withdrawals.
 * ════════════════════════════════════════════════════════════════════════ */
typedef struct {
    char            account_id[16];
    char            holder_name[64];
    char            pin[8];
    Role            role;
    double          balance;
    int             active;         /* 1 = open, 0 = closed */
    pthread_mutex_t lock;           /* per-account mutex (4.3) */
} Account;

/* Header of the shared memory segment */
typedef struct {
    int             count;
    pthread_mutex_t global_lock;    /* guards adding / removing accounts */
    Account         accounts[MAX_ACCOUNTS];
} SharedBank;

/* ════════════════════════════════════════════════════════════════════════
 * 4.5  SOCKET PROGRAMMING — Request / Response over TCP
 * ════════════════════════════════════════════════════════════════════════ */
typedef struct {
    char    account_id[16];
    char    pin[8];
    Role    role;                   /* claimed role — server validates */
    TxnType txn_type;
    double  amount;
    char    target_id[16];         /* TRANSFER / OPEN_ACCT target */
    char    new_pin[8];            /* OPEN_ACCT initial PIN */
    double  initial_balance;       /* OPEN_ACCT seed balance */
} Request;

typedef struct {
    int    success;
    char   message[1024];          /* human-readable result */
    double balance;                /* current balance after operation */
} Response;

/* ════════════════════════════════════════════════════════════════════════
 * 4.6  IPC — FraudEvent sent over pipe (server → fraud detector)
 * ════════════════════════════════════════════════════════════════════════ */
typedef struct {
    char    account_id[16];
    TxnType txn_type;
    double  amount;
    time_t  timestamp;
} FraudEvent;

/* ── Utility: safe send/recv for binary structs over TCP ─────────────── */
static inline int send_all(int fd, const void *buf, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, (const char *)buf + sent, len - sent, 0);
        if (n <= 0) return -1;
        sent += (size_t)n;
    }
    return 0;
}

static inline int recv_all(int fd, void *buf, size_t len) {
    size_t got = 0;
    while (got < len) {
        ssize_t n = recv(fd, (char *)buf + got, len - got, 0);
        if (n <= 0) return -1;
        got += (size_t)n;
    }
    return 0;
}

#endif /* COMMON_H */
