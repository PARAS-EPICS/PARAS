#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
Run ClientCATest (the PARAS client core, CA provider) against a PARAS CA
server, restarting the server once when the test asks for it.

    python3 tests/client_ca_test.py <ClientCATest> <CAServerDemo> <support.dbd>
"""
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = 18064


def start_server(server, dbd):
    env = dict(os.environ, EPICS_CA_SERVER_PORT=str(PORT), EPICS_CA_REPEATER_PORT=str(PORT + 1),
               EPICS_CAS_BEACON_ADDR_LIST='127.0.0.1')
    log = tempfile.TemporaryFile()
    proc = subprocess.Popen([server, os.path.join(HERE, 'db', 'ca_e2e.db'), dbd], env=env,
                            stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT)
    time.sleep(0.8)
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
    srv = start_server(server, dbd)
    env = dict(os.environ, EPICS_CA_ADDR_LIST='127.0.0.1', EPICS_CA_AUTO_ADDR_LIST='NO',
               EPICS_CA_SERVER_PORT=str(PORT), EPICS_CA_CONN_TMO='5')
    client = subprocess.Popen([test], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True)
    rc = 1
    try:
        for line in client.stdout:
            sys.stdout.write(line)
            if line.strip() == 'RESTART':
                stop_server(srv)
                time.sleep(0.5)
                srv = start_server(server, dbd)
                client.stdin.write('\n')
                client.stdin.flush()
        rc = client.wait(timeout=60)
    finally:
        if client.poll() is None:
            client.kill()
        stop_server(srv)
    return rc


if __name__ == '__main__':
    sys.exit(main())
