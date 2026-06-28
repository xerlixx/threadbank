# Contributing to ThreadBank

Thanks for your interest! Contributions, bug reports, and feature ideas are welcome.

## Prerequisites

- GCC (≥ 9)
- GNU Make
- POSIX-compatible OS: **Linux**, **macOS**, or **WSL on Windows**
- Python 3 (for running the test suite)

## Getting Started

```bash
# 1. Fork and clone
git clone https://github.com/xerlixx/threadbank.git
cd threadbank

# 2. Build
make

# 3. Run the server (Terminal 1)
./bank_server

# 4. Run a client (Terminal 2+)
./atm_client

# 5. Run the automated test suite (Terminal 2, while server is running)
python3 test_all.py
```

## Code Style

- Follow the existing C style: 4-space indentation, `snake_case`, POSIX-only headers
- Every function that touches shared state must hold the appropriate mutex
- New transaction types must be added to **both** `common.h` (enum) and the permission matrix (`is_allowed()`)

## Submitting a Pull Request

1. Create a feature branch: `git checkout -b feature/your-feature`
2. Make your changes and verify `make` succeeds with no warnings (`-Wall -Wextra`)
3. Run `python3 test_all.py` — all tests must pass
4. Open a PR with a clear description of what you changed and why

## Reporting Issues

Open a GitHub Issue with:
- Your OS + GCC version
- Steps to reproduce
- Expected vs. actual behaviour

## Areas for Contribution

- [ ] Persistent account storage (JSON/SQLite instead of in-memory seed)
- [ ] TLS-encrypted socket communication
- [ ] Web dashboard for live transaction monitoring
- [ ] Additional fraud detection heuristics
- [ ] Unit tests for individual server components
