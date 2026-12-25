#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
Run ArchiverMongoTest against a real MongoDB (PARAS_TEST_MONGO_URI, default
mongodb://localhost:27017) and a PARAS CA+PVA server.

    python3 tests/archiver_mongo_test.py <ArchiverMongoTest> <CAPVAServerDemo> <support.dbd>
"""
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
CA_PORT, PVA_TCP, PVA_UDP = 18564, 18575, 18576


def main():
    test, server, dbd = sys.argv[1:4]
    scratch = tempfile.mkdtemp(prefix='paras-archiver-mongo-')
    db = os.path.join(scratch, 'test.db')
    with open(db, 'w') as f:
        for name in ('ca_e2e.db', 'group_llrf.db'):
            f.write(open(os.path.join(HERE, 'db', name)).read() + '\n')
    senv = dict(os.environ, EPICS_CA_SERVER_PORT=str(CA_PORT), EPICS_CA_REPEATER_PORT=str(CA_PORT + 1),
                EPICS_CAS_BEACON_ADDR_LIST='127.0.0.1', EPICS_PVA_SERVER_PORT=str(PVA_TCP),
                EPICS_PVA_BROADCAST_PORT=str(PVA_UDP))
    srv = subprocess.Popen([server, db, dbd], env=senv, stdin=subprocess.PIPE, stdout=tempfile.TemporaryFile(),
                           stderr=subprocess.STDOUT)
    time.sleep(1.0)
    env = dict(os.environ, EPICS_PVA_ADDR_LIST='127.0.0.1', EPICS_PVA_AUTO_ADDR_LIST='NO',
               EPICS_PVA_BROADCAST_PORT=str(PVA_UDP), EPICS_PVA_SERVER_PORT=str(PVA_TCP),
               EPICS_CA_ADDR_LIST='127.0.0.1', EPICS_CA_AUTO_ADDR_LIST='NO', EPICS_CA_SERVER_PORT=str(CA_PORT))
    try:
        return subprocess.run([test], env=env, timeout=120).returncode
    finally:
        srv.stdin.close()
        srv.terminate()
        try:
            srv.wait(timeout=10)
        except subprocess.TimeoutExpired:
            srv.kill()
        os.unlink(db)
        os.rmdir(scratch)


if __name__ == '__main__':
    sys.exit(main())
