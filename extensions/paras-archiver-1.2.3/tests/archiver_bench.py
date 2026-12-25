#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
Archiver throughput benchmark: a PARAS IOC with N calc records counting up
every PERIOD, archived by monitor over CA or PVA.

    python3 tests/archiver_bench.py <ArchiverBench> <CAPVAServerDemo> <support.dbd>
        [--records 100] [--period "10 ms"] [--seconds 10] [--protocol pva]
        [--storage memory|files|mongodb] [--uri mongodb://localhost:27017]
"""
import argparse
import os
import subprocess
import sys
import tempfile
import time

CA_PORT, PVA_TCP, PVA_UDP = 18664, 18675, 18676


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('bench'); ap.add_argument('server'); ap.add_argument('dbd')
    ap.add_argument('--records', type=int, default=100)
    ap.add_argument('--period', default='10 ms')
    ap.add_argument('--seconds', type=float, default=10)
    ap.add_argument('--protocol', default='pva', choices=['ca', 'pva'])
    ap.add_argument('--storage', default='memory', choices=['memory', 'files', 'mongodb'])
    ap.add_argument('--uri', default='mongodb://localhost:27017')
    a = ap.parse_args()
    db = tempfile.NamedTemporaryFile('w', suffix='.db', delete=False)
    for i in range(a.records):
        db.write('record(calc, "BENCH:C%d") {\n    field(SCAN, "%s")\n    field(INPA, "BENCH:C%d NPP")\n'
                 '    field(CALC, "A+1")\n}\n' % (i, a.period, i))
    db.close()
    senv = dict(os.environ, EPICS_CA_SERVER_PORT=str(CA_PORT), EPICS_CA_REPEATER_PORT=str(CA_PORT + 1),
                EPICS_CAS_BEACON_ADDR_LIST='127.0.0.1', EPICS_PVA_SERVER_PORT=str(PVA_TCP),
                EPICS_PVA_BROADCAST_PORT=str(PVA_UDP))
    srv = subprocess.Popen([a.server, db.name, a.dbd], env=senv, stdin=subprocess.PIPE,
                           stdout=tempfile.TemporaryFile(), stderr=subprocess.STDOUT)
    time.sleep(1.5)
    env = dict(os.environ, EPICS_PVA_ADDR_LIST='127.0.0.1', EPICS_PVA_AUTO_ADDR_LIST='NO',
               EPICS_PVA_BROADCAST_PORT=str(PVA_UDP), EPICS_PVA_SERVER_PORT=str(PVA_TCP),
               EPICS_CA_ADDR_LIST='127.0.0.1', EPICS_CA_AUTO_ADDR_LIST='NO', EPICS_CA_SERVER_PORT=str(CA_PORT))
    print('IOC: %d calc records, SCAN "%s"' % (a.records, a.period))
    sys.stdout.flush()
    try:
        return subprocess.run([a.bench, a.protocol, str(a.records), str(a.seconds), a.storage, a.uri],
                              env=env, timeout=a.seconds + 120).returncode
    finally:
        srv.stdin.close(); srv.terminate()
        try:
            srv.wait(timeout=10)
        except subprocess.TimeoutExpired:
            srv.kill()
        os.unlink(db.name)


if __name__ == '__main__':
    sys.exit(main())
