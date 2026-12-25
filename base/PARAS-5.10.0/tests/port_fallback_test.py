#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""Two IOCs on one machine with the same ports, as EPICS allows.

    python3 tests/port_fallback_test.py BUILD_DIR IOC DBD

The second IOC finds the CA and PVA TCP ports taken, serves on free ports
and announces them; the UDP search ports are shared. A broadcast search
(the default address list) must reach both IOCs over CA and PVA. Uses
private ports (PARAS_FALLBACK_PORT_BASE, default 26064).
"""
import os
import subprocess
import sys
import tempfile
import time

build, ioc, dbd = sys.argv[1:4]
BASE = int(os.environ.get('PARAS_FALLBACK_PORT_BASE', '26064'))
ENV = dict(os.environ,
           EPICS_CA_SERVER_PORT=str(BASE), EPICS_CA_REPEATER_PORT=str(BASE + 1),
           EPICS_PVA_SERVER_PORT=str(BASE + 11), EPICS_PVA_BROADCAST_PORT=str(BASE + 12))
for k in ('EPICS_CA_ADDR_LIST', 'EPICS_PVA_ADDR_LIST', 'EPICS_CA_AUTO_ADDR_LIST', 'EPICS_PVA_AUTO_ADDR_LIST'):
    ENV.pop(k, None)

failures = 0


def check(name, ok, detail=''):
    global failures
    print(('PASS ' if ok else 'FAIL ') + name + ('' if ok else '   ' + detail))
    failures += 0 if ok else 1


def get(tool, pv):
    p = subprocess.run([os.path.join(build, tool), '-t', '-w', '3', pv], capture_output=True, text=True,
                       timeout=20, env=ENV)
    return p.stdout.strip()


tmp = tempfile.mkdtemp(prefix='paras-fallback-')
procs, logs = [], []
for i, value in enumerate(('11', '22')):
    db = os.path.join(tmp, f'ioc{i}.db')
    with open(db, 'w') as f:
        f.write(f'record(ai, "FB:IOC{i}") {{\n    field(INP, "{value}")\n    field(PINI, "YES")\n}}\n')
    log = open(os.path.join(tmp, f'ioc{i}.log'), 'w+')
    procs.append(subprocess.Popen([ioc, db, dbd], stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT,
                                  text=True, env=ENV))
    logs.append(log)
    time.sleep(1.5)
try:
    time.sleep(1)
    check('first IOC running', procs[0].poll() is None)
    check('second IOC running (ports taken)', procs[1].poll() is None)
    logs[1].seek(0)
    text = logs[1].read()
    check('second IOC moved CA TCP port', f'TCP port {BASE} is in use' in text, text[-400:])
    check('second IOC moved PVA TCP port', f'PVA TCP port {BASE + 11} is in use' in text, text[-400:])
    check('CA reaches first IOC', get('paras-caget', 'FB:IOC0') == '11')
    check('CA reaches second IOC (announced port)', get('paras-caget', 'FB:IOC1') == '22')
    check('PVA reaches first IOC', get('paras-pvget', 'FB:IOC0') == '11')
    check('PVA reaches second IOC (announced port)', get('paras-pvget', 'FB:IOC1') == '22')
finally:
    for p in procs:
        if p.stdin:
            p.stdin.close()
        p.terminate()
        p.wait(timeout=5)
print('port_fallback_test: ' + ('PASS (second IOC serves on free TCP ports, both found over CA and PVA)'
                                if failures == 0 else f'{failures} FAILED'))
sys.exit(1 if failures else 0)
