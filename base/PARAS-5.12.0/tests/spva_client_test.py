#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
Secure PVA in the PARAS client (Client/ClientPVA.cpp): the PARAS client tools
(paras-pvget, paras-pvput, paras-pvmonitor, paras-pvinfo) against
PVAServerDemo with TLS, and FakePvacms for the status of the server's
certificate.

    python3 tests/spva_client_test.py <build dir> <support.dbd>

Variants: PARAS_SPVA_SINGLE_LEVEL=1 (root signs every certificate, as
PVACMS does), PARAS_SPVA_KEY=rsa (RSA keys). The build directory holds PVAServerDemo, FakePvacms and paras-client (with its
tool links), all built with PARAS_PROTO_SPVA=y (OpenSSL).

Covered (SPVA spec sections in brackets):
  Discovery      a client with a keychain asks for "tls" and "tcp" and goes
                 TLS to a TLS server; without one it stays plain [12.2]
  x509           the client presents its certificate, selects "x509"; the
                 server logs CN=operator1 [5.2, 6.1, 11.1]
  PVA over TLS   get, put, a monitor; paras-pvinfo shows the security line
  Server check   the server certificate must chain to the client's CA
                 certificates: a client trusting another CA refuses it [4.6]
  No client cert a keychain with CA certificates only: TLS without a client
                 certificate, accepted by a client_cert=optional server as
                 anonymous over TLS, refused by the default (require)
  TLS only       PARAS_CLIENT_TLS_ONLY=YES: no fallback to plain pvAccess
  Bad keychain   unreadable / wrong password: one line on stderr, plain PVA
  Board server   PARAS_SPVA_MBED_SERVER=<PVAServerDemo built with
                 PARAS_TLS_BACKEND=mbedtls>: the same client against the Mbed
                 TLS server the boards run (PEM keychain), x509 get/put
  Cert status    a server certificate naming a status PV: no status in time
                 -> refused; VALID with a signed OCSP response -> used;
                 REVOKED -> refused; REVOKED during a monitor -> connection
                 closed; VALID signed by another CA -> not believed;
                 no_revocation_check -> used unchecked [7.3.1, 8.4, 15.2]
"""
import os
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, 'spva'))
import make_test_pki as pki_tool  # noqa: E402

build, dbd = (os.path.abspath(a) for a in sys.argv[1:3])
IOC = os.path.join(build, 'PVAServerDemo')
FAKE = os.path.join(build, 'FakePvacms')
DB = os.path.join(HERE, 'db', 'spva_test.db')
BASE = int(os.environ.get('PARAS_SPVA_CLIENT_PORT_BASE', '21500'))
PKI = tempfile.mkdtemp(prefix='paras-spva-client-')
SERVER_PV = 'CERT:STATUS:0badc0de:00000000000000000042'
failures, checks = [], [0]


def check(cond, what, detail=''):
    checks[0] += 1
    if not cond:
        failures.append(what)
        print('FAIL:', what)
        if detail:
            print('      ' + detail.replace('\n', '\n      '))


def pki(name):
    return os.path.join(PKI, name)


class Process:
    """A child whose output is collected by a thread."""

    def __init__(self, argv, env):
        self.p = subprocess.Popen(argv, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, universal_newlines=True, env=env,
                                  cwd=HERE, bufsize=1)
        self.lines = []
        self.lock = threading.Lock()
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        for line in self.p.stdout:
            with self.lock:
                self.lines.append(line.rstrip('\n'))

    def text(self):
        with self.lock:
            return '\n'.join(self.lines)

    def mark(self):
        with self.lock:
            return len(self.lines)

    def wait_for(self, needle, timeout=10.0, start=0):
        end = time.time() + timeout
        while time.time() < end:
            with self.lock:
                for k in range(start, len(self.lines)):
                    if needle in self.lines[k]:
                        return k
            time.sleep(0.05)
        return None

    def command(self, line):
        self.p.stdin.write(line + '\n')
        self.p.stdin.flush()

    def stop(self):
        try:
            self.command('exit')
            self.p.wait(timeout=10)
        except Exception:  # noqa: BLE001
            self.p.kill()
            self.p.wait()


def clean_env():
    env = dict(os.environ)
    for k in list(env):
        if k.startswith(('EPICS_PVA', 'EPICS_CA', 'PARAS_CLIENT', 'PARAS_SPVA')):
            del env[k]
    return env


class Server(Process):
    """PVAServerDemo: plain TCP base, UDP base+1, TLS base+2."""

    def __init__(self, slot, keychain='server.p12', options=None, status_service=None, ioc=IOC):
        self.base = BASE + 10 * slot
        self.udp = self.base + 1
        env = clean_env()
        env.update(EPICS_PVA_SERVER_PORT=str(self.base), EPICS_PVA_BROADCAST_PORT=str(self.udp),
                   EPICS_PVAS_BROADCAST_PORT=str(self.base + 3),
                   EPICS_PVAS_BEACON_ADDR_LIST='127.0.0.1', EPICS_PVAS_TLS_PORT=str(self.base + 2),
                   EPICS_PVAS_TLS_KEYCHAIN=pki(keychain),
                   EPICS_PVA_ADDR_LIST='127.0.0.1:%d' % (status_service or self.base + 9),
                   EPICS_PVA_AUTO_ADDR_LIST='NO')
        if keychain == 'server.p12':
            env['EPICS_PVAS_TLS_KEYCHAIN_PWD_FILE'] = pki('server.pwd')
        if options:
            env['EPICS_PVAS_TLS_OPTIONS'] = options
        super().__init__([ioc, DB, dbd], env)
        self.up = self.wait_for('SPVA: TLS on port', 20) is not None
        time.sleep(0.2)


class Fake(Process):
    def __init__(self):
        self.udp = BASE + 91
        super().__init__([FAKE, str(self.udp), str(BASE + 92)], clean_env())
        check(self.wait_for('ready', 10) is not None, 'FakePvacms started')

    def set(self, name, state, der=None):
        n = self.mark()
        self.command('set %s %s %s' % (name, state, der.hex() if der else '-'))
        check(self.wait_for('ok', 5, n) is not None, 'FakePvacms set %s %s' % (name, state))


def tool(name, args, server, keychain=None, extra=None, wait=4, also=None, timeout=30):
    """Run paras-<name>; (exit code, stdout, stderr)."""
    env = clean_env()
    targets = ['127.0.0.1:%d' % server.udp] + (['127.0.0.1:%d' % also] if also else [])
    env.update(EPICS_PVA_ADDR_LIST=' '.join(targets), EPICS_PVA_AUTO_ADDR_LIST='NO',
               PARAS_CLIENT_PROVIDER='pva')
    if keychain:
        env['EPICS_PVA_TLS_KEYCHAIN'] = pki(keychain)
    env.update(extra or {})
    r = subprocess.run([os.path.join(build, 'paras-' + name), '-w', str(wait)] + args, env=env,
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True,
                       timeout=timeout)
    return r.returncode, r.stdout, r.stderr


def security(out):
    for line in out.splitlines():
        if 'Security:' in line:
            return line.split('Security:', 1)[1].strip()
    return ''


# PARAS_SPVA_SINGLE_LEVEL=1: one CA signs every certificate, as PVACMS does;
# PARAS_SPVA_KEY=rsa: RSA-2048 keys (make_test_pki.py).
pki_tool.main(PKI, single_level=os.environ.get('PARAS_SPVA_SINGLE_LEVEL') == '1')
server_status_cert = pki_tool.load_p12_cert(pki('server_status.p12'))

# ---- 1. x509 over TLS ---------------------------------------------------------------
srv = Server(0)
check(srv.up, 'server with TLS started', srv.text())
try:
    n = srv.mark()
    rc, out, err = tool('pvget', ['SPVA:AO'], srv, 'client.p12')
    check(rc == 0 and 'SPVA:AO' in out, 'pvget over TLS', out + err)
    check(srv.wait_for('client authenticated: x509 CN=operator1', 5, n) is not None,
          'server: x509 CN=operator1')

    rc, out, err = tool('pvinfo', ['SPVA:AO'], srv, 'client.p12')
    sec = security(out)
    check(sec.startswith('TLS x509, server CN=paras-gw'), 'pvinfo: TLS x509 and server subject', out + err)
    check(sec.endswith('certificate status unchecked'), 'pvinfo: no status PV -> unchecked', sec)

    rc, out, err = tool('pvput', ['SPVA:AO', '42.5'], srv, 'client.p12')
    check(rc == 0, 'pvput over TLS', out + err)
    rc, out, err = tool('pvget', ['-t', 'SPVA:AO'], srv, 'client.p12')
    check(out.strip().endswith('42.5'), 'value written over TLS read back', out + err)

    rc, out, err = tool('pvmonitor', ['-c', '1', 'SPVA:AO'], srv, 'client.p12')
    check(rc == 0 and '42.5' in out, 'monitor over TLS', out + err)

    # No keychain: plain pvAccess to the same server.
    n = srv.mark()
    rc, out, err = tool('pvinfo', ['SPVA:AO'], srv)
    check(security(out) == 'plain (anonymous)', 'no keychain: plain', out + err)
    check(srv.wait_for('client authenticated', 1, n) is None, 'no keychain: no TLS session')

    # TLS only.
    rc, out, err = tool('pvget', ['SPVA:AO'], srv, extra={'PARAS_CLIENT_TLS_ONLY': 'YES'}, wait=2)
    check(rc != 0 and 'not connected' in out, 'TLS only, no keychain: not connected', out + err)
    check('TLS only is set' in err, 'TLS only, no keychain: told on stderr', err)
    rc, out, err = tool('pvget', ['SPVA:AO'], srv, 'client.p12', extra={'PARAS_CLIENT_TLS_ONLY': 'YES'})
    check(rc == 0, 'TLS only with keychain: connected', out + err)

    # The server certificate must chain to our CA certificates.
    rc, out, err = tool('pvget', ['SPVA:AO'], srv, 'client_foreign.p12', wait=2)
    check(rc != 0, 'client trusting another CA: not connected', out + err)
    check('server certificate:' in err and 'handshake' in err, 'foreign CA: reason on stderr', err)
    check(err.count('handshake with') == 1, 'reason told once, not per retry', err)

    # Keychain with CA certificates only: the default server requires a client certificate.
    rc, out, err = tool('pvget', ['SPVA:AO'], srv, 'server_trustonly.p12', wait=2)
    check(rc != 0, 'no client certificate, client_cert=require: refused', out + err)

    # Unusable keychains: plain PVA, one line on stderr.
    rc, out, err = tool('pvinfo', ['SPVA:AO'], srv, 'server.p12')   # password needed
    check('Secure PVA unusable' in err and 'using plain pvAccess' in err, 'wrong password: told', err)
    check(security(out) == 'plain (anonymous)', 'wrong password: plain PVA', out)
    rc, out, err = tool('pvinfo', ['SPVA:AO'], srv, 'missing.p12')
    check('cannot open keychain' in err, 'missing keychain: told', err)
    rc, out, err = tool('pvinfo', ['SPVA:AO'], srv, 'server.p12',
                        extra={'EPICS_PVA_TLS_KEYCHAIN_PWD_FILE': pki('server.pwd')})
    check(security(out).startswith('TLS x509'), 'keychain with password file: TLS x509 '
          '(a gateway certificate is also a client certificate)', out + err)
finally:
    srv.stop()

# ---- 2. client_cert=optional: TLS without a client certificate --------------------------
srv = Server(1, keychain='server_nopw.p12', options='client_cert=optional')
try:
    n = srv.mark()
    rc, out, err = tool('pvinfo', ['SPVA:AO'], srv, 'server_trustonly.p12')
    check(security(out).startswith('TLS anonymous, server CN=paras-gw'),
          'CA certificates only: TLS anonymous', out + err)
    check(srv.wait_for('client authenticated: anonymous', 5, n) is not None and
          srv.wait_for('(TLS)', 1, n) is not None, 'server: anonymous over TLS', srv.text()[-2000:])
finally:
    srv.stop()

# ---- 2a. the boards' Mbed TLS server ------------------------------------------------------
MBED_SERVER = os.environ.get('PARAS_SPVA_MBED_SERVER')
if MBED_SERVER:
    from cryptography.hazmat.primitives import serialization
    from cryptography.hazmat.primitives.serialization import pkcs12
    with open(pki('server_nopw.p12'), 'rb') as f:
        key, cert, cas = pkcs12.load_key_and_certificates(f.read(), None)
    with open(pki('server_nopw.pem'), 'wb') as f:
        f.write(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                  serialization.NoEncryption()) +
                b''.join(c.public_bytes(serialization.Encoding.PEM) for c in [cert] + list(cas)))
    srv = Server(3, keychain='server_nopw.pem', ioc=os.path.abspath(MBED_SERVER))
    check(srv.up, 'Mbed TLS server started', srv.text())
    try:
        n = srv.mark()
        rc, out, err = tool('pvput', ['SPVA:AO', '7.25'], srv, 'client.p12')
        check(rc == 0, 'Mbed TLS server: pvput over TLS', out + err)
        rc, out, err = tool('pvinfo', ['SPVA:AO'], srv, 'client.p12')
        check(security(out).startswith('TLS x509, server CN=paras-gw'), 'Mbed TLS server: TLS x509', out + err)
        rc, out, err = tool('pvget', ['-t', 'SPVA:AO'], srv, 'client.p12')
        check(out.strip().endswith('7.25'), 'Mbed TLS server: value read back', out + err)
        check(srv.wait_for('client authenticated: x509 CN=operator1', 5, n) is not None,
              'Mbed TLS server: x509 CN=operator1')
    finally:
        srv.stop()
else:
    print('(board server check skipped: PARAS_SPVA_MBED_SERVER not set)')

# ---- 3. server certificate status ---------------------------------------------------------
fake = Fake()
# The server does not gate itself here: the client's check is under test.
srv = Server(2, keychain='server_status.p12', options='no_revocation_check')
try:
    FAST = {'PARAS_SPVA_ADMISSION_WAIT_MS': '1500'}
    rc, out, err = tool('pvget', ['SPVA:AO'], srv, 'client.p12', extra=FAST, also=fake.udp, wait=3)
    check(rc != 0 and 'no status for the server certificate from ' + SERVER_PV in err,
          'status PV not served: refused when the wait ends', out + err)

    fake.set(SERVER_PV, 'VALID', pki_tool.ocsp_response(PKI, server_status_cert))
    rc, out, err = tool('pvinfo', ['SPVA:AO'], srv, 'client.p12', also=fake.udp)
    check(security(out).endswith('certificate status GOOD'), 'VALID + signed OCSP: GOOD, connected', out + err)

    fake.set(SERVER_PV, 'VALID', pki_tool.ocsp_response(PKI, server_status_cert, signer='foreign'))
    rc, out, err = tool('pvget', ['SPVA:AO'], srv, 'client.p12', extra=FAST, also=fake.udp, wait=3)
    check(rc != 0 and 'no status for the server certificate' in err,
          'VALID signed by another CA: not believed', out + err)

    fake.set(SERVER_PV, 'REVOKED', pki_tool.ocsp_response(PKI, server_status_cert, status='revoked'))
    rc, out, err = tool('pvget', ['SPVA:AO'], srv, 'client.p12', also=fake.udp, wait=3)
    check(rc != 0 and 'refused: server certificate BAD (REVOKED)' in err, 'REVOKED: refused', out + err)

    rc, out, err = tool('pvinfo', ['SPVA:AO'], srv, 'client.p12', also=fake.udp,
                        extra={'EPICS_PVA_TLS_OPTIONS': 'no_revocation_check'})
    check(security(out).endswith('certificate status unchecked'), 'no_revocation_check: used unchecked',
          out + err)

    # Revoked while a monitor runs: the connection is closed.
    fake.set(SERVER_PV, 'VALID', pki_tool.ocsp_response(PKI, server_status_cert))
    env = clean_env()
    env.update(EPICS_PVA_ADDR_LIST='127.0.0.1:%d 127.0.0.1:%d' % (srv.udp, fake.udp),
               EPICS_PVA_AUTO_ADDR_LIST='NO', EPICS_PVA_TLS_KEYCHAIN=pki('client.p12'))
    mon = Process([os.path.join(build, 'paras-pvmonitor'), '-w', '5', 'SPVA:AO'], env)
    connected = mon.wait_for('SPVA:AO', 8) is not None
    check(connected, 'monitor connected (status GOOD)', mon.text())
    n = mon.mark()
    fake.set(SERVER_PV, 'REVOKED', pki_tool.ocsp_response(PKI, server_status_cert, status='revoked'))
    check(mon.wait_for('closed Secure PVA connection', 8, n) is not None, 'REVOKED during a monitor: closed',
          mon.text())
    check(mon.wait_for('disconnected', 3, n) is not None, 'monitor reports the disconnect', mon.text())
    mon.p.terminate()
    mon.p.wait()
finally:
    srv.stop()
    fake.stop()

print('%d checks, %d failed' % (checks[0], len(failures)))
sys.exit(1 if failures else 0)
