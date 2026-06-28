# ═══════════════════════════════════════════════════════════════
#  Simulated ATM Network — Makefile
#  Targets: bank_server   atm_client   clean
#
#  Requires: GCC, POSIX (Linux / macOS / WSL on Windows)
# ═══════════════════════════════════════════════════════════════

CC      = gcc
CFLAGS  = -Wall -Wextra -g -O2 -D_GNU_SOURCE
LDFLAGS = -lpthread

TARGETS = bank_server atm_client

.PHONY: all clean run-server run-client test

all: $(TARGETS)

bank_server: bank_server.c common.h
	$(CC) $(CFLAGS) -o $@ bank_server.c $(LDFLAGS)

atm_client: atm_client.c common.h
	$(CC) $(CFLAGS) -o $@ atm_client.c $(LDFLAGS)

# Run automated test suite (requires bank_server already running)
test:
	python3 test_all.py

clean:
	rm -f $(TARGETS) transactions.log fraud_alerts.log server_output.txt

run-server: bank_server
	./bank_server

run-client: atm_client
	./atm_client
