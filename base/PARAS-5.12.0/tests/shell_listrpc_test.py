#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""IOC shell `listRPC` in a PVA image and a CA-only image.

    python3 tests/shell_listrpc_test.py IOC DBD [--ca-only]

PVA image: lists the registered RPC services (PVAServerDemo and
CAPVAServerDemo register PARAS:DEMO:ADD) and the built-in server channel.
CA-only image: says the IOC does not serve PVA, exit status 0.
"""
import os
import subprocess
import sys

ioc, dbd = sys.argv[1:3]
ca_only = '--ca-only' in sys.argv
db = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'db', 'paras_full_check.db')
port = int(os.environ.get('PARAS_LISTRPC_PORT_BASE', '28064'))
env = dict(os.environ, EPICS_CA_SERVER_PORT=str(port), EPICS_CA_REPEATER_PORT=str(port + 1),
           EPICS_PVA_SERVER_PORT=str(port + 11), EPICS_PVA_BROADCAST_PORT=str(port + 12))
r = subprocess.run([ioc, db, dbd], input='listRPC\nhelp\nexit\n', capture_output=True, text=True,
                   timeout=60, env=env)
out = r.stdout + r.stderr
failures = []
if 'listrpc - ' not in out.lower():
    failures.append('listRPC missing from help')
if ca_only:
    if 'does not serve PVA' not in out:
        failures.append('CA-only image: expected "does not serve PVA"')
else:
    if 'PARAS:DEMO:ADD' not in out or 'Total: 1 RPC service(s)' not in out:
        failures.append('PVA image: PARAS:DEMO:ADD and the total not listed')
    if 'server    (built in' not in out:
        failures.append('PVA image: built-in server channel not listed')
if failures:
    print('ShellListRpcTest: FAIL: ' + '; '.join(failures))
    print(out[-1500:])
    sys.exit(1)
print('ShellListRpcTest: PASS (' + ('CA-only: no PVA, reported' if ca_only
                                     else 'PARAS:DEMO:ADD and the built-in server channel listed') + ')')
