#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
Run ClientPVATest (the PARAS client core, pvAccess provider) against a PARAS
CA+PVA server with tests/db/ca_e2e.db and tests/db/group_llrf.db, restarting the
server once when the test asks for it.

    python3 tests/client_pva_test.py <ClientPVATest> <CAPVAServerDemo> <support.dbd>
"""
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
CA_PORT, PVA_TCP, PVA_UDP = 18264, 18275, 18276


def database():
    db = tempfile.NamedTemporaryFile('w', suffix='.db', delete=False)
    for name in ('ca_e2e.db', 'group_llrf.db'):
        db.write(open(os.path.join(HERE, 'db', name)).read() + '\n')
    db.close()
    return db.name


def start_server(server, db, dbd):
    env = dict(os.environ, EPICS_CA_SERVER_PORT=str(CA_PORT), EPICS_CA_REPEATER_PORT=str(CA_PORT + 1),
               EPICS_CAS_BEACON_ADDR_LIST='127.0.0.1', EPICS_PVA_SERVER_PORT=str(PVA_TCP),
               EPICS_PVA_BROADCAST_PORT=str(PVA_UDP))
    log = tempfile.TemporaryFile()
    proc = subprocess.Popen([server, db, dbd], env=env, stdin=subprocess.PIPE, stdout=log,
                            stderr=subprocess.STDOUT)
    time.sleep(1.0)
    return proc


def stop_server(proc):
    proc.stdin.close()
    proc.terminate()
    try:
        proc.wait(timeout=10)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()


def main():
    test, server, dbd = sys.argv[1:4]
    db = database()
    srv = start_server(server, db, dbd)
    env = dict(os.environ, EPICS_PVA_ADDR_LIST='127.0.0.1', EPICS_PVA_AUTO_ADDR_LIST='NO',
               EPICS_PVA_BROADCAST_PORT=str(PVA_UDP), EPICS_PVA_SERVER_PORT=str(PVA_TCP),
               EPICS_CA_ADDR_LIST='127.0.0.1', EPICS_CA_AUTO_ADDR_LIST='NO',
               EPICS_CA_SERVER_PORT=str(CA_PORT), EPICS_CA_CONN_TMO='5')
    env['PARAS_CLIENT_DEBUG'] = '1'     # probe traffic is counted below
    client = subprocess.Popen([test], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True)
    rc = 1
    try:
        echoes = 0
        for line in client.stdout:
            if line.startswith('[paras pva client]'):
                if 'probed us' in line or 'echoed our answer' in line:
                    echoes += 1
                continue
            sys.stdout.write(line)
            if line.strip() == 'RESTART':
                stop_server(srv)
                time.sleep(0.5)
                srv = start_server(server, db, dbd)
                client.stdin.write('\n')
                client.stdin.flush()
        rc = client.wait(timeout=180)
        # About two probes a minute per connection are normal; an ECHO
        # ping-pong between client and server produces thousands.
        if echoes > 200:
            print('client_pva_test: FAIL: %d ECHO messages from the server (a ping-pong)' % echoes)
            rc = 1
        else:
            print('client_pva_test: %d ECHO messages from the server (no ping-pong)' % echoes)
    finally:
        if client.poll() is None:
            client.kill()
        stop_server(srv)
        os.unlink(db)
    return rc


if __name__ == '__main__':
    sys.exit(main())
