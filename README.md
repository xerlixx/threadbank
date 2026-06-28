<div align="center">

# 🏦 ThreadBank

### A thread-safe, multi-process ATM network built on raw POSIX primitives

[![Build](https://github.com/xerlixx/threadbank/actions/workflows/build.yml/badge.svg)](https://github.com/xerlixx/threadbank/actions/workflows/build.yml)
![Language](https://img.shields.io/badge/language-C%20%28POSIX%29-blue?logo=c)
![Platform](https://img.shields.io/badge/platform-Linux%20%7C%20macOS%20%7C%20WSL-lightgrey?logo=linux)
![License](https://img.shields.io/badge/license-MIT-green)
![Threads](https://img.shields.io/badge/concurrency-pthreads-orange)

</div>

---

**ThreadBank** is a fully functional bank simulation written in pure C, with no external libraries beyond POSIX. It demonstrates how a real financial system handles concurrency, inter-process communication, fraud detection, and role-based access control — all using the fundamental OS primitives that power production software.

> Built as part of *EGC 301P — Operating Systems Lab* and extended as a portfolio demonstration project.

---

## ✨ Features at a Glance

| Feature | Implementation |
|---|---|
| 🔐 **Role-Based Access Control** | Three-tier auth (Customer / Teller / Admin) enforced server-side on every request |
| 🧵 **Multi-threaded Server** | One `pthread` per ATM connection — fully concurrent, deadlock-safe |
| 🔒 **Fine-Grained Locking** | Per-account `pthread_mutex_t` prevents lost updates and dirty reads |
| 🗄️ **Shared Memory IPC** | `shmget` / `shmat` — all account data lives in a shared memory segment |
| 📡 **TCP Socket Network** | Binary `Request`/`Response` structs sent over reliable TCP connections |
| 🔩 **File Locking** | `fcntl(F_SETLKW)` write-locks on `transactions.log` — safe concurrent writes |
| 🕵️ **Fraud Detector** | Forked child process reads a `pipe()` stream and flags suspicious patterns in real time |
| ⚡ **Deadlock Prevention** | TRANSFER always locks accounts in sorted index order (classic dining-philosophers fix) |

---

## 🗂️ Project Structure

```
threadbank/
├── common.h          # Shared types, structs, enums, inline helpers
├── bank_server.c     # Central bank server (spawns fraud detector, handles all clients)
├── atm_client.c      # Interactive ATM terminal — run multiple copies simultaneously
├── Makefile          # Build system (make / make clean / make test)
├── test_all.py       # Automated test suite (27 assertions across 6 test sections)
├── .github/
│   └── workflows/
│       └── build.yml # CI: auto-compile check on every push
├── CONTRIBUTING.md
└── LICENSE
```

---

## 🧠 OS Concepts Demonstrated

```
┌─────────────────────────────────────────────────────────────────────┐
│                        THREADBANK ARCHITECTURE                      │
└─────────────────────────────────────────────────────────────────────┘

  ATM Client 1 ──┐
  ATM Client 2 ──┤── TCP Sockets (4.5) ──► Bank Server  [main process]
  ATM Client N ──┘                              │
                                                │  pthread_create per client (4.3)
                                  ┌─────────────┴──────────────┐
                                  │  Thread 1: handle_client() │
                                  │  Thread 2: handle_client() │
                                  │  Thread N: handle_client() │
                                  └─────────────┬──────────────┘
                                                │
                              ┌─────────────────▼──────────────────────┐
                              │  Shared Memory (4.6a) — shmget / shmat │
                              │  SharedBank { Account[32] }            │
                              │  Each Account → pthread_mutex_t (4.3)  │
                              └─────────────────┬──────────────────────┘
                                                │
                              ┌─────────────────▼──────────────────────┐
                              │  fcntl write-lock → transactions.log   │
                              │  (File Locking — 4.2)                  │
                              └─────────────────┬──────────────────────┘
                                                │
                              ┌─────────────────▼──────────────────────┐
                              │  pipe() write → FraudEvent struct      │
                              │  (IPC Pipe — 4.6b)                     │
                              └─────────────────┬──────────────────────┘
                                                │ fork()
                              ┌─────────────────▼──────────────────────┐
                              │  Fraud Detector  [child process]        │
                              │  Reads pipe → applies heuristic rules  │
                              │  Writes alerts → fraud_alerts.log      │
                              └────────────────────────────────────────┘
```

---

## 🚀 Quick Start

### Prerequisites

> **Windows users**: Run everything inside **WSL** (`wsl` in your terminal).

```bash
# Ubuntu / Debian / WSL
sudo apt update && sudo apt install -y gcc make python3
```

### Build

```bash
git clone https://github.com/xerlixx/threadbank.git
cd threadbank
make
```

### Run

**Terminal 1 — Start the Bank Server:**
```bash
./bank_server
```

**Terminal 2, 3, … — Launch ATM Clients (concurrently):**
```bash
./atm_client
```

### Run Automated Tests

```bash
# While bank_server is running in another terminal:
python3 test_all.py
```

Expected output:
```
─────────────────────────────────────────────────────
  1. CUSTOMER OPERATIONS (ACC001 / PIN 1111)
─────────────────────────────────────────────────────
  [PASS] Balance check
  [PASS] Deposit $500 → $3000
  [PASS] Withdraw $200 → $2800
  ...
═══════════════════════════════════════════════════════
  TOTAL:  27 PASSED  |  0 FAILED
═══════════════════════════════════════════════════════
```

---

## 👤 Seed Accounts

| Account ID | Name          | PIN  | Role     | Balance    |
|------------|---------------|------|----------|------------|
| ACC001     | Alice Johnson | 1111 | Customer | $2,500.00  |
| ACC002     | Bob Smith     | 2222 | Customer | $800.00    |
| ACC003     | Carol Davis   | 3333 | Customer | $15,000.00 |
| ACC004     | Dave Wilson   | 4444 | Customer | $600.00    |
| TEL001     | Eve Martinez  | 5555 | Teller   | —          |
| TEL002     | Frank Lee     | 6666 | Teller   | —          |
| ADM001     | Grace Kim     | 9999 | Admin    | —          |

---

## 🔐 Role Permissions Matrix

| Operation        | Customer | Teller | Admin |
|-----------------|:--------:|:------:|:-----:|
| Check Balance   | ✅ (own) | ✅ (any) | ✅ |
| Withdraw        | ✅       | ✅       | ✅ |
| Deposit         | ✅       | ✅       | ✅ |
| Transfer        | ✅       | ✅       | ✅ |
| Open Account    | ❌       | ✅       | ✅ |
| Close Account   | ❌       | ✅       | ✅ |
| View Txn Log    | ❌       | ❌       | ✅ |
| View Fraud Alerts | ❌     | ❌       | ✅ |
| List All Accounts | ❌     | ❌       | ✅ |

---

## 🕵️ Fraud Detection

The fraud detector runs as a **separate process** (via `fork()`), communicating with the server via a `pipe()`. It watches for:

| Rule | Trigger | Alert |
|------|---------|-------|
| Large Withdrawal | Single withdrawal ≥ $5,000 | `LARGE_WITHDRAWAL` |
| Rapid Withdrawals | > 3 withdrawals from same account within 60 seconds | `RAPID_WITHDRAWALS` |

**To trigger Rule 1**: Log in as `ACC003` (Carol, balance $15,000) → Withdraw $6,000  
**To trigger Rule 2**: Make 4+ withdrawals in rapid succession from any account

Alerts appear in `fraud_alerts.log` and on the server terminal in real time.

---

## 🏁 Concurrency Demo (Race Condition Test)

This demonstrates why mutexes matter:

1. Open **two** ATM terminals simultaneously
2. Log into `ACC004` (Dave Wilson, balance = $600) from **both**
3. From both terminals, attempt to **Withdraw $500** at the same time
4. **Expected**: One succeeds, one gets `"Insufficient funds"` — the per-account `pthread_mutex_t` prevents the lost-update race condition

---

## 🛠️ Makefile Targets

```bash
make          # Build bank_server and atm_client
make clean    # Remove binaries and log files
make run-server   # Build + run the server
make run-client   # Build + run one client
```

---

## 🧹 Cleanup

```bash
make clean

# If shared memory persists after a crash:
ipcs -m              # list shared memory segments
ipcrm -m <shmid>     # manually remove by id
```

---

## 🤝 Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) for build instructions, code style, and how to submit a PR.

---

## 📄 License

[MIT](LICENSE) © 2024 xerlixx
