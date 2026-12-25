#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
Run ArchiverTest and a smoke test of the paras-archiver program against a
PARAS CA+PVA server with tests/db/ca_e2e.db and tests/db/group_llrf.db.

    python3 tests/archiver_test.py <ArchiverTest> <paras-archiver> <CAPVAServerDemo> <support.dbd>
"""
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
CA_PORT, PVA_TCP, PVA_UDP = 18464, 18475, 18476
CLIENT_ENV = dict(EPICS_PVA_ADDR_LIST='127.0.0.1', EPICS_PVA_AUTO_ADDR_LIST='NO',
                  EPICS_PVA_BROADCAST_PORT=str(PVA_UDP), EPICS_PVA_SERVER_PORT=str(PVA_TCP),
                  EPICS_CA_ADDR_LIST='127.0.0.1', EPICS_CA_AUTO_ADDR_LIST='NO',
                  EPICS_CA_SERVER_PORT=str(CA_PORT), EPICS_CA_CONN_TMO='5')


def start_server(server, db, dbd):
    env = dict(os.environ, EPICS_CA_SERVER_PORT=str(CA_PORT), EPICS_CA_REPEATER_PORT=str(CA_PORT + 1),
               EPICS_CAS_BEACON_ADDR_LIST='127.0.0.1', EPICS_PVA_SERVER_PORT=str(PVA_TCP),
               EPICS_PVA_BROADCAST_PORT=str(PVA_UDP))
    proc = subprocess.Popen([server, db, dbd], env=env, stdin=subprocess.PIPE, stdout=tempfile.TemporaryFile(),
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


def smoke(program, scratch):
    """paras-archiver with file storage: starts, archives, stops on SIGINT."""
    cfg = os.path.join(scratch, 'smoke.json')
    archive = os.path.join(scratch, 'smoke-archive')
    json.dump({'name': 'smoke', 'storage': {'type': 'files', 'directory': archive,
                                            'spool_directory': os.path.join(scratch, 'smoke-spool'),
                                            'flush_seconds': 0.2},
               'pvs': ['XP:AO', {'name': 'CA:SO', 'protocol': 'ca'}, 'LLRF:CAV1']}, open(cfg, 'w'))
    env = dict(os.environ, **CLIENT_ENV)
    p = subprocess.Popen([program, '--config', cfg, '--status-seconds', '0.5'], env=env,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    time.sleep(2.5)
    p.send_signal(signal.SIGINT)
    out, _ = p.communicate(timeout=15)
    files = os.listdir(archive) if os.path.isdir(archive) else []
    docs = [json.loads(l) for f in files for l in open(os.path.join(archive, f)) if l.strip()]
    pvs = {d['meta']['pv'] for d in docs if d['event'] == 'value'}
    ok = (p.returncode == 0 and 'connected 3/3' in out and 'stopped' in out and
          pvs == {'XP:AO', 'CA:SO', 'LLRF:CAV1'})
    bad = subprocess.run([program, '--config', os.path.join(scratch, 'missing.json')], stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, text=True)
    ok = ok and bad.returncode == 1 and 'cannot read' in bad.stdout
    # Command line: help, no configuration, options without their value, an
    # unknown option, a hybrid storage configuration.
    def cli(*args):
        r = subprocess.run([program] + list(args), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                           timeout=10)
        return r.returncode, r.stdout
    for h in ('--help', '-h'):
        rc, out = cli(h)
        ok = ok and rc == 0 and '--config' in out
        if not (rc == 0 and '--config' in out):
            print('paras-archiver %s: rc %d, %r' % (h, rc, out[-200:]))
    for args in ([], ['--config'], ['--status-seconds'], ['--status-seconds', '1'], ['--bogus']):
        rc, out = cli(*args)
        if rc == 0:
            print('paras-archiver %s should fail: %r' % (' '.join(args), out[-200:]))
        ok = ok and rc != 0
    hybrid_cfg = os.path.join(scratch, 'hybrid.json')
    json.dump({'storage': {'type': 'hybrid', 'directory': os.path.join(scratch, 'h'),
                           'waveform_file': os.path.join(scratch, 'h.h5')}, 'pvs': ['XP:AO']}, open(hybrid_cfg, 'w'))
    hp = subprocess.Popen([program, '--config', hybrid_cfg, '--status-seconds', '100'], stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, env=env)
    try:
        hout, _ = hp.communicate(timeout=3)
    except subprocess.TimeoutExpired:
        hp.send_signal(signal.SIGINT)
        hout, _ = hp.communicate(timeout=15)
    ok = ok and hp.returncode is not None and hp.returncode >= 0
    mongo_cfg = os.path.join(scratch, 'mongo.json')
    json.dump({'storage': {'type': 'mongodb'}, 'pvs': ['XP:AO']}, open(mongo_cfg, 'w'))
    # Without the driver the archiver refuses this configuration at once. With
    # it, it runs (archiving to the local MongoDB, or spooling if none): stop
    # it with SIGINT as an operator would, and expect a clean exit.
    m = subprocess.Popen([program, '--config', mongo_cfg, '--status-seconds', '100'], stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, text=True, env=env)
    try:
        mout, _ = m.communicate(timeout=3)
        running = False
    except subprocess.TimeoutExpired:
        running = True
        m.send_signal(signal.SIGINT)
        try:
            mout, _ = m.communicate(timeout=15)
        except subprocess.TimeoutExpired:
            m.kill()
            mout, _ = m.communicate()
            mout += '\n(did not stop within 15 s of SIGINT)'
    if 'without the MongoDB C++ driver' in mout:
        ok = ok and not running and m.returncode == 1
        mongo = 'built without the MongoDB driver: reported clearly'
    else:
        stopped = running and m.returncode == 0 and 'stopped' in mout
        if not stopped:
            print('mongodb storage with the driver did not start and stop cleanly:\n' + mout[-800:])
        ok = ok and stopped
        mongo = 'built with the MongoDB driver: started and stopped cleanly'
    # Crossing liveness probes must not start an ECHO ping-pong, nor drop the connection.
    xs = subprocess.Popen([sys.executable, os.path.join(HERE, 'pva_echo_crossing_server.py'), '18977', '18978', '13'],
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    time.sleep(0.5)
    xcfg = os.path.join(scratch, 'crossing.json')
    json.dump({'name': 'crossing', 'storage': {'type': 'files', 'directory': os.path.join(scratch, 'crossing'),
                                               'spool_directory': os.path.join(scratch, 'crossing-spool')},
               'pvs': ['CROSSING:PV']}, open(xcfg, 'w'))
    xenv = dict(os.environ, EPICS_PVA_ADDR_LIST='127.0.0.1', EPICS_PVA_AUTO_ADDR_LIST='NO', EPICS_PVA_BROADCAST_PORT='18977',
                EPICS_PVA_SERVER_PORT='18978', EPICS_CA_CONN_TMO='5', PARAS_CLIENT_DEBUG='1')
    xp = subprocess.Popen([program, '--config', xcfg, '--status-seconds', '100'], env=xenv, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True)
    time.sleep(12)
    xp.send_signal(signal.SIGINT)
    xout, _ = xp.communicate(timeout=15)
    srv_out, _ = xs.communicate(timeout=10)
    echoes = int(srv_out.strip().split()[-1]) if srv_out.strip() else -1
    crossed = 'echoed our answer back' in xout
    dropped = 'down: no response' in xout
    xok = 0 <= echoes < 50 and crossed and not dropped
    print('ECHO crossing test: %s (%d client ECHOs in 12 s, bounce recognised: %s, connection kept: %s)'
          % ('PASS' if xok else 'FAIL', echoes, crossed, not dropped))
    ok = ok and xok
    print('paras-archiver smoke test: %s (%d documents from %s; %s)' % ('PASS' if ok else 'FAIL', len(docs),
                                                                        ', '.join(sorted(pvs)), mongo))
    if not ok:
        print(out)
    return ok


def main():
    test, program, server, dbd = sys.argv[1:5]
    scratch = tempfile.mkdtemp(prefix='paras-archiver-')
    db = os.path.join(scratch, 'test.db')
    with open(db, 'w') as f:
        for name in ('ca_e2e.db', 'group_llrf.db'):
            f.write(open(os.path.join(HERE, 'db', name)).read() + '\n')
    srv = start_server(server, db, dbd)
    env = dict(os.environ, **CLIENT_ENV)
    client = subprocess.Popen([test, scratch], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True)
    rc = 1
    try:
        for line in client.stdout:
            sys.stdout.write(line)
            if line.strip() == 'RESTART':
                stop_server(srv)
                time.sleep(0.5)
                srv = start_server(server, db, dbd)
                client.stdin.write('\n')
                client.stdin.flush()
        rc = client.wait(timeout=120)
        if not smoke(program, scratch):
            rc = 1
    finally:
        if client.poll() is None:
            client.kill()
        stop_server(srv)
        shutil.rmtree(scratch, ignore_errors=True)
    return rc


if __name__ == '__main__':
    sys.exit(main())
