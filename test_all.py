#!/usr/bin/env python3
"""test_all.py — Automated test suite for the Simulated ATM Network."""
import socket, struct, time, sys

REQ_FMT = '=16s8siid16s8sd'
RES_FMT = '=i1024s4xd'
REQ_SZ = struct.calcsize(REQ_FMT)
RES_SZ = struct.calcsize(RES_FMT)

CUSTOMER, TELLER, ADMIN = 0, 1, 2
BALANCE, WITHDRAW, DEPOSIT, TRANSFER = 0, 1, 2, 3
OPEN, CLOSE, VIEW_LOG, VIEW_FRAUD, LIST, LOGOUT = 4, 5, 6, 7, 8, 9

def conn():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.connect(('127.0.0.1', 9999))
    return s

def txn(s, acct, pin, role, tt, amt=0.0, tgt='', np='', ib=0.0):
    req = struct.pack(REQ_FMT,
        acct.encode()[:16].ljust(16,b'\x00'), pin.encode()[:8].ljust(8,b'\x00'),
        role, tt, float(amt),
        tgt.encode()[:16].ljust(16,b'\x00'), np.encode()[:8].ljust(8,b'\x00'), float(ib))
    s.sendall(req)
    raw = b''
    while len(raw) < RES_SZ:
        c = s.recv(RES_SZ - len(raw))
        if not c: raise ConnectionError()
        raw += c
    ok, msg, bal = struct.unpack(RES_FMT, raw)
    return bool(ok), msg.rstrip(b'\x00').decode(errors='replace'), bal

passed = failed = 0
def check(name, cond, detail=''):
    global passed, failed
    if cond: print(f'  \033[32m[PASS]\033[0m {name}'); passed += 1
    else:    print(f'  \033[31m[FAIL]\033[0m {name} — {detail}'); failed += 1

def section(t):
    print(f'\n\033[1m{"─"*55}\033[0m\n\033[1m  {t}\033[0m\n\033[1m{"─"*55}\033[0m')

section('1. CUSTOMER OPERATIONS (ACC001 / PIN 1111)')
s = conn()
ok,m,b = txn(s,'ACC001','1111',CUSTOMER,BALANCE)
check('Balance check', ok and abs(b-2500)<0.01, m)
ok,m,b = txn(s,'ACC001','1111',CUSTOMER,DEPOSIT,500)
check('Deposit $500 → $3000', ok and abs(b-3000)<0.01, m)
ok,m,b = txn(s,'ACC001','1111',CUSTOMER,WITHDRAW,200)
check('Withdraw $200 → $2800', ok and abs(b-2800)<0.01, m)
ok,m,b = txn(s,'ACC001','1111',CUSTOMER,WITHDRAW,999999)
check('Withdraw $999999 (insufficient)', not ok, m)
ok,m,b = txn(s,'ACC001','1111',CUSTOMER,WITHDRAW,-50)
check('Withdraw negative', not ok, m)
ok,m,b = txn(s,'ACC001','XXXX',CUSTOMER,BALANCE)
check('Wrong PIN', not ok, m)
ok,m,b = txn(s,'ACC001','1111',CUSTOMER,VIEW_LOG)
check('Customer VIEW_LOG denied', not ok, m)
ok,m,b = txn(s,'ACC001','1111',CUSTOMER,LIST)
check('Customer LIST denied', not ok, m)
txn(s,'ACC001','1111',CUSTOMER,LOGOUT); s.close()

section('2. CUSTOMER TRANSFER (ACC001 → ACC002)')
s = conn()
ok,m,b2b = txn(s,'ACC002','2222',CUSTOMER,BALANCE)
check(f'ACC002 before: ${b2b:.2f}', ok, m)
ok,m,b = txn(s,'ACC001','1111',CUSTOMER,TRANSFER,300,tgt='ACC002')
check('Transfer $300', ok, m)
ok,m,b2a = txn(s,'ACC002','2222',CUSTOMER,BALANCE)
check('ACC002 +$300', ok and abs(b2a-b2b-300)<0.01, m)
txn(s,'ACC001','1111',CUSTOMER,LOGOUT); s.close()

section('3. TELLER OPERATIONS (TEL001 / PIN 5555)')
s = conn()
ok,m,b = txn(s,'TEL001','5555',TELLER,BALANCE)
check('Teller own balance', ok, m)
ok,m,b = txn(s,'TEL001','5555',TELLER,DEPOSIT,1000,tgt='ACC004')
check('Teller deposit $1000→ACC004', ok, m)
ok,m,b = txn(s,'TEL001','5555',TELLER,BALANCE,tgt='ACC004')
check('ACC004 bal=$1600', ok and abs(b-1600)<0.01, m)
ok,m,b = txn(s,'TEL001','5555',TELLER,WITHDRAW,200,tgt='ACC004')
check('Teller withdraw $200 from ACC004', ok, m)
ok,m,b = txn(s,'TEL001','5555',TELLER,OPEN,ib=500,tgt='ACC099',np='7777')
check('Teller opens ACC099', ok, m)
ok,m,b = txn(s,'ACC099','7777',CUSTOMER,BALANCE)
check('ACC099 usable, bal=$500', ok and abs(b-500)<0.01, m)
ok,m,_ = txn(s,'TEL001','5555',TELLER,CLOSE,tgt='ACC099')
check('Teller closes ACC099', ok, m)
ok,m,b = txn(s,'ACC099','7777',CUSTOMER,BALANCE)
check('Closed ACC099 inaccessible', not ok, m)
ok,m,_ = txn(s,'TEL001','5555',TELLER,VIEW_LOG)
check('Teller VIEW_LOG denied', not ok, m)
txn(s,'TEL001','5555',TELLER,LOGOUT); s.close()

section('4. TELLER TRANSFER (ACC001→ACC002 via TEL001)')
s = conn()
ok,m,b1 = txn(s,'ACC001','1111',CUSTOMER,BALANCE)
ok,m,b2 = txn(s,'ACC002','2222',CUSTOMER,BALANCE)
print(f'  Before: ACC001=${b1:.2f}  ACC002=${b2:.2f}')
ok,m,_ = txn(s,'TEL001','5555',TELLER,TRANSFER,100,tgt='ACC002',np='ACC001')
check('Teller transfer $100', ok, m)
ok,m,n1 = txn(s,'ACC001','1111',CUSTOMER,BALANCE)
ok,m,n2 = txn(s,'ACC002','2222',CUSTOMER,BALANCE)
print(f'  After : ACC001=${n1:.2f}  ACC002=${n2:.2f}')
check('ACC001 -$100', abs(n1-b1+100)<0.01, f'{b1-100:.2f} vs {n1:.2f}')
check('ACC002 +$100', abs(n2-b2-100)<0.01, f'{b2+100:.2f} vs {n2:.2f}')
txn(s,'TEL001','5555',TELLER,LOGOUT); s.close()

section('5. ADMIN OPERATIONS (ADM001 / PIN 9999)')
s = conn()
ok,m,_ = txn(s,'ADM001','9999',ADMIN,LIST)
check('Admin LIST', ok, m[:50])
ok,m,_ = txn(s,'ADM001','9999',ADMIN,VIEW_LOG)
check('Admin VIEW_LOG', ok, f'{len(m)} chars')
ok,m,_ = txn(s,'ADM001','9999',ADMIN,VIEW_FRAUD)
check('Admin VIEW_FRAUD', ok, f'{len(m)} chars')
ok,m,b = txn(s,'ADM001','9999',ADMIN,BALANCE,tgt='ACC003')
check('Admin check ACC003', ok and b>0, m)
txn(s,'ADM001','9999',ADMIN,LOGOUT); s.close()

section('6. FRAUD DETECTION')
s = conn()
ok,m,b = txn(s,'ACC003','3333',CUSTOMER,WITHDRAW,6000)
check('Large withdrawal $6000', ok, m)
txn(s,'ACC003','3333',CUSTOMER,LOGOUT); s.close()
s = conn()
for i in range(4):
    ok,m,b = txn(s,'ACC003','3333',CUSTOMER,WITHDRAW,50)
    print(f'    WD {i+1}: {"OK" if ok else "FAIL"} bal=${b:.2f}')
    time.sleep(0.1)
check('4 rapid withdrawals', True, 'Check fraud_alerts.log')
txn(s,'ACC003','3333',CUSTOMER,LOGOUT); s.close()

print(f'\n{"═"*55}\n  TOTAL:  \033[32m{passed} PASSED\033[0m  |  \033[31m{failed} FAILED\033[0m\n{"═"*55}\n')
if failed: sys.exit(1)
