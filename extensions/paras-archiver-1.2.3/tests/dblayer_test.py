#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
Run DBLayerTest against private database servers started for the test.

    python3 tests/dblayer_test.py ./build/LINUX/DBLayerTest <scratch-dir>

Starts, when the programs are installed:
  - PostgreSQL (initdb/pg_ctl from PATH or /usr/lib/postgresql/*/bin) on a free
    port, with a SCRAM-SHA-256 user `paras` and an md5 user `parasmd5`
    (schema `archive`); as root the cluster runs as the `postgres` user;
  - redis-server on a free port, with a password.
Backends whose server is not installed are skipped (reported), not failed.
Set PARAS_TEST_PG_URI / PARAS_TEST_REDIS_URI yourself to use running servers.
"""
import glob
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time


def free_port():
    s = socket.socket()
    s.bind(('127.0.0.1', 0))
    port = s.getsockname()[1]
    s.close()
    return port


def wait_port(port, seconds=20):
    end = time.time() + seconds
    while time.time() < end:
        try:
            socket.create_connection(('127.0.0.1', port), timeout=0.5).close()
            return True
        except OSError:
            time.sleep(0.1)
    return False


def pg_bin(name):
    found = shutil.which(name)
    if found:
        return found
    hits = sorted(glob.glob('/usr/lib/postgresql/*/bin/' + name))
    return hits[-1] if hits else None


class Postgres:
    def __init__(self, scratch):
        self.dir = None
        self.port = free_port()
        self.ok = False
        self.reason = ''
        self.runas = []
        initdb, pg_ctl, psql = pg_bin('initdb'), pg_bin('pg_ctl'), pg_bin('psql')
        if not (initdb and pg_ctl and psql):
            self.reason = 'PostgreSQL server not installed'
            return
        self.pg_ctl, self.psql = pg_ctl, psql
        self.dir = tempfile.mkdtemp(prefix='paras-pg-', dir='/tmp')
        if os.geteuid() == 0:
            try:
                import pwd
                pw = pwd.getpwnam('postgres')
            except KeyError:
                self.reason = 'running as root and there is no postgres user'
                return
            os.chown(self.dir, pw.pw_uid, pw.pw_gid)
            self.runas = ['runuser', '-u', 'postgres', '--']
        data = os.path.join(self.dir, 'data')
        r = subprocess.run(self.runas + [initdb, '-D', data, '-U', 'postgres', '--auth-local=trust',
                                         '--auth-host=scram-sha-256', '-E', 'UTF8'],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if r.returncode != 0:
            self.reason = 'initdb failed: ' + r.stdout[-400:]
            return
        hba = os.path.join(data, 'pg_hba.conf')
        lines = open(hba).read()
        open(hba, 'w').write('host all parasmd5 127.0.0.1/32 md5\n' + lines)
        r = subprocess.run(self.runas + [pg_ctl, '-D', data, '-l', os.path.join(self.dir, 'log'), '-w',
                                         '-o', '-p %d -k %s -c listen_addresses=127.0.0.1' % (self.port, self.dir),
                                         'start'],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if r.returncode != 0 or not wait_port(self.port):
            self.reason = 'PostgreSQL did not start: ' + r.stdout[-400:]
            return
        self.data = data
        # One -c per statement: CREATE DATABASE cannot run in a transaction block.
        steps = (('postgres', ["CREATE ROLE paras LOGIN PASSWORD 'secret'",
                               "SET password_encryption = 'md5'; CREATE ROLE parasmd5 LOGIN PASSWORD 'md5pass'",
                               "CREATE DATABASE paras_test OWNER paras"]),
                 ('paras_test', ["CREATE SCHEMA archive AUTHORIZATION parasmd5",
                                 "GRANT CONNECT ON DATABASE paras_test TO parasmd5"]))
        for db, statements in steps:
            args = []
            for st in statements:
                args += ['-c', st]
            r = subprocess.run(self.runas + [psql, '-h', self.dir, '-p', str(self.port), '-U', 'postgres', '-d', db,
                                             '-v', 'ON_ERROR_STOP=1', '-q'] + args,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            if r.returncode != 0:
                self.reason = 'setup SQL failed: ' + r.stdout[-400:]
                return
        self.ok = True

    def uri(self):
        return 'postgresql://paras:secret@127.0.0.1:%d/paras_test' % self.port

    def md5_uri(self):
        return 'postgresql://parasmd5:md5pass@127.0.0.1:%d/paras_test' % self.port

    def stop(self):
        if self.dir and os.path.isdir(os.path.join(self.dir, 'data')):
            subprocess.run(self.runas + [self.pg_ctl, '-D', os.path.join(self.dir, 'data'), '-m', 'immediate', 'stop'],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if self.dir:
            shutil.rmtree(self.dir, ignore_errors=True)


class Redis:
    def __init__(self, scratch):
        self.proc = None
        self.ok = False
        self.reason = ''
        self.port = free_port()
        exe = shutil.which('redis-server')
        if not exe:
            self.reason = 'redis-server not installed'
            return
        self.dir = tempfile.mkdtemp(prefix='paras-redis-', dir='/tmp')
        self.proc = subprocess.Popen([exe, '--port', str(self.port), '--bind', '127.0.0.1', '--save', '',
                                      '--appendonly', 'no', '--dir', self.dir, '--requirepass', 'redispw'],
                                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if not wait_port(self.port):
            self.reason = 'redis-server did not start'
            return
        self.ok = True

    def uri(self):
        return 'redis://:redispw@127.0.0.1:%d/3' % self.port

    def stop(self):
        if self.proc:
            self.proc.terminate()
            try:
                self.proc.wait(5)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        shutil.rmtree(getattr(self, 'dir', ''), ignore_errors=True)


def main():
    program = sys.argv[1]
    scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix='dblayer-')
    os.makedirs(scratch, exist_ok=True)
    env = dict(os.environ)
    servers = []
    notes = []
    try:
        if 'PARAS_TEST_PG_URI' not in env:
            pg = Postgres(scratch)
            servers.append(pg)
            if pg.ok:
                env['PARAS_TEST_PG_URI'] = pg.uri()
                env['PARAS_TEST_PG_MD5_URI'] = pg.md5_uri()
            else:
                notes.append('postgresql: ' + pg.reason)
        if 'PARAS_TEST_REDIS_URI' not in env:
            rd = Redis(scratch)
            servers.append(rd)
            if rd.ok:
                env['PARAS_TEST_REDIS_URI'] = rd.uri()
            else:
                notes.append('redis: ' + rd.reason)
        for n in notes:
            print('dblayer_test: ' + n)
        r = subprocess.run([program, scratch], env=env, timeout=600)
        return r.returncode
    finally:
        for s in servers:
            s.stop()


if __name__ == '__main__':
    sys.exit(main())
