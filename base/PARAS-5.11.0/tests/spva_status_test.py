#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
Secure PVA certificate status (phase 2) end to end: PVAServerDemo (SPVA
build) watches CERT:STATUS PVs served by FakePvacms, whose OCSP responses
are signed by the test CA as PVACMS signs them; Python TLS 1.3 clients speak
pvAccess to it.

    python3 tests/spva_status_test.py <PVAServerDemo> <support.dbd> <FakePvacms>

Covered (SPVA spec sections in brackets):
  own certificate   TLS offered only once its status is GOOD; UNKNOWN: TLS
                    not offered (searches answer tcp, TLS connects refused),
                    sessions paused; GOOD again: TLS back; REVOKED: TLS off
                    for good, sessions closed [7.3.1 local-cert gate, 8.4]
  client admission  GOOD: admitted; REVOKED: refused (give-up rule); a
                    stale OCSP response: refused; VALID without a signature
                    from our CA, or with an OCSP response about another
                    certificate: not believed, refused when the admission
                    wait ends [7.3, 7.3.1, 17.5]
  live session      UNKNOWN pauses it (requests held, monitor updates held,
                    the socket stays open), GOOD resumes it; REVOKED closes
                    it [8.4, 15.2]
  plain PVA         unchanged throughout
"""
import os
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'tools'))
sys.path.insert(0, os.path.join(HERE, 'spva'))
import make_test_pki as pki_tool  # noqa: E402
import pva_client as pv  # noqa: E402

ioc, dbd, fake_bin = (os.path.abspath(a) for a in sys.argv[1:4])
DB = os.path.join(HERE, 'db', 'spva_test.db')
BASE = int(os.environ.get('PARAS_SPVA_STATUS_PORT_BASE', '21300'))
PKI = tempfile.mkdtemp(prefix='paras-spva-status-')
SERVER_PV = 'CERT:STATUS:0badc0de:00000000000000000042'
CLIENT_PV = 'CERT:STATUS:0badc0de:00000000000000000077'
failures, checks = [], [0]


def check(cond, what):
    checks[0] += 1
    if not cond:
        failures.append(what)
        print('FAIL:', what)


class Process:
    """A child whose output is collected by a thread, so the test can wait
    for a log line."""

    def __init__(self, argv, env=None):
        self.p = subprocess.Popen(argv, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, universal_newlines=True, env=env, cwd=HERE, bufsize=1)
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

    def wait_for(self, needle, timeout=10.0, start=0):
        """Index of the first line from `start` on that contains `needle`."""
        end = time.time() + timeout
        while time.time() < end:
            with self.lock:
                for k in range(start, len(self.lines)):
                    if needle in self.lines[k]:
                        return k
            time.sleep(0.05)
        return None

    def mark(self):
        with self.lock:
            return len(self.lines)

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


class Fake(Process):
    def __init__(self):
        super().__init__([fake_bin, str(BASE + 20), str(BASE + 21)])
        check(self.wait_for('ready', 10) is not None, 'FakePvacms started')

    def set(self, name, state, der=None):
        n = self.mark()
        self.command('set %s %s %s' % (name, state, der.hex() if der else '-'))
        check(self.wait_for('ok', 5, n) is not None, 'FakePvacms set %s %s' % (name, state))


def ocsp(cert, **kw):
    return pki_tool.ocsp_response(PKI, cert, **kw)


def start_server():
    env = dict(os.environ, EPICS_PVA_SERVER_PORT=str(BASE), EPICS_PVA_BROADCAST_PORT=str(BASE + 1),
               EPICS_PVAS_BROADCAST_PORT=str(BASE + 3), EPICS_PVAS_BEACON_ADDR_LIST='127.0.0.1',
               EPICS_PVAS_TLS_PORT=str(BASE + 2),
               EPICS_PVAS_TLS_KEYCHAIN=os.path.join(PKI, 'server_status.p12'),
               EPICS_PVA_ADDR_LIST='127.0.0.1:%d' % (BASE + 20), EPICS_PVA_AUTO_ADDR_LIST='NO',
               PARAS_SPVA_ADMISSION_WAIT_MS='3000')
    for k in ('EPICS_PVAS_TLS_OPTIONS', 'EPICS_PVA_TLS_OPTIONS', 'EPICS_PVAS_TLS_KEYCHAIN_PWD_FILE'):
        env.pop(k, None)
    return Process([ioc, DB, dbd], env)


# ---- clients ----------------------------------------------------------------------
def tls_socket(port, client, timeout=5.0):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    ctx.check_hostname = False
    ctx.load_verify_locations(os.path.join(PKI, 'root.pem'))
    ctx.minimum_version = ctx.maximum_version = ssl.TLSVersion.TLSv1_3
    ctx.load_cert_chain(os.path.join(PKI, client + '.crt'), os.path.join(PKI, client + '.key'))
    raw = socket.create_connection(('127.0.0.1', port), timeout=timeout)
    return ctx.wrap_socket(raw, server_hostname=None)


class SpvaClient(pv.PVAClient):
    """pva_client over TLS, selecting x509 as a PVXS client does."""

    def __init__(self, sock):
        self.s = sock
        self.buf = b''
        self.pending = []
        self.next_id = 0x100
        self.expect(0x01, deadline=time.time() + 8)
        self.send(0x01, struct.pack('<IHH', 16384, 0x7fff, 0) + pv.pstr('x509') + b'\xff')
        p = self.expect(0x09, deadline=time.time() + 5)
        self.validated = p[0] == 0xFF


def admitted(port, client='client_status'):
    """A validated SPVA client, or None when the server drops it."""
    try:
        c = SpvaClient(tls_socket(port, client, timeout=8))
        return c if c.validated else None
    except (ssl.SSLError, OSError, ConnectionError):
        return None


def closed(c, timeout=5.0):
    """True when the server ends the session within `timeout`."""
    try:
        c.s.settimeout(timeout)
        while True:
            if not c.s.recv(4096):
                return True
    except socket.timeout:
        return False
    except (ssl.SSLError, OSError):
        return True


def search(udp_port, protocols, name='SPVA:AO'):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(('127.0.0.1', 0))
    s.settimeout(1.5)
    body = struct.pack('<IB3x', 0x5151, 0x81) + b'\0' * 10 + b'\xff\xff' + bytes([127, 0, 0, 1])
    body += struct.pack('<H', s.getsockname()[1]) + pv.size(len(protocols))
    body += b''.join(pv.pstr(x) for x in protocols)
    body += struct.pack('<H', 1) + struct.pack('<I', 7) + pv.pstr(name)
    s.sendto(struct.pack('<BBBBI', 0xCA, 2, 0, 0x03, len(body)) + body, ('127.0.0.1', udp_port))
    try:
        data, _ = s.recvfrom(1500)
    except socket.timeout:
        return None
    finally:
        s.close()
    p = data[8:]
    order = '>' if data[2] & 0x80 else '<'
    return pv.rstr(p, 34)[0], struct.unpack_from(order + 'H', p, 32)[0]


def get_value(c, sid, timeout):
    """GET of `value` within `timeout`, or None when no reply comes."""
    try:
        ioid = c._id()
        c.req(0x0A, sid, ioid, 0x08, pv.pvreq('value'))
        p = c.expect(0x0A, ioid, deadline=time.time() + timeout)
        ok, i = pv.status(p, 5)
        d, _ = pv.rdesc(p, i)
        c.req(0x0A, sid, ioid, 0x00)
        p = c.expect(0x0A, ioid, deadline=time.time() + timeout)
        ok, i = pv.status(p, 5)
        _, i = pv.bitset(p, i)
        return pv.rval(p, i, d)[0]['value']
    except socket.timeout:
        return None


def wake(c):
    """An ECHO: a paused server notices a resumed status at its next message."""
    c.send(0x02, b'')


def main():
    pki_tool.main(PKI, single_level=True)
    server_cert = pki_tool.load_p12_cert(os.path.join(PKI, 'server_status.p12'))
    client_cert = pki_tool.load_cert(os.path.join(PKI, 'client_status.crt'))

    fake = Fake()
    fake.set(SERVER_PV, 'VALID', ocsp(server_cert))
    fake.set(CLIENT_PV, 'VALID', ocsp(client_cert))
    srv = start_server()
    TLS, UDP = BASE + 2, BASE + 1
    try:
        # Own certificate GOOD: TLS offered.
        check(srv.wait_for("this server's certificate is GOOD: TLS offered", 15) is not None,
              'own certificate GOOD -> TLS offered')
        check(search(UDP, ['tls', 'tcp']) == ('tls', TLS), 'search answers tls once own status is GOOD')

        # Admission and a live session.
        c1 = admitted(TLS)
        check(c1 is not None, 'client with a GOOD certificate admitted')
        if c1 is None:
            return
        sid = c1.channel('SPVA:AO')
        check(get_value(c1, sid, 3) == 1.5, 'GET over the admitted session')
        mon = c1.monitor(c1.channel('SPVA:SCANNED'))
        c1.next_update(mon, timeout=3)

        # Client UNKNOWN: paused, socket kept.
        n = srv.mark()
        fake.set(CLIENT_PV, 'PENDING')
        check(srv.wait_for('certificate status %s: UNKNOWN' % CLIENT_PV, 5, n) is not None,
              'client status PENDING -> UNKNOWN')
        time.sleep(0.5)
        for _ in range(20):                       # drain what was already sent
            try:
                c1.next_update(mon, timeout=0.2)
            except socket.timeout:
                break
        check(get_value(c1, sid, 2) is None, 'paused session: GET held')
        try:
            c1.next_update(mon, timeout=1.5)
            check(False, 'paused session: monitor updates held')
        except socket.timeout:
            check(True, 'paused session: monitor updates held')
        check(not closed(c1, 0.5), 'paused session: socket kept open')

        # GOOD again: resumes.
        fake.set(CLIENT_PV, 'VALID', ocsp(client_cert))
        time.sleep(0.5)
        wake(c1)
        ioid_reply = None
        try:
            ioid_reply = c1.expect(0x0A, deadline=time.time() + 5)   # the held GET's INIT reply
        except socket.timeout:
            pass
        check(ioid_reply is not None, 'resumed session: held GET answered')
        try:
            c1.next_update(mon, timeout=3)
            check(True, 'resumed session: monitor updates again')
        except socket.timeout:
            check(False, 'resumed session: monitor updates again')

        # REVOKED: closed.
        n = srv.mark()
        fake.set(CLIENT_PV, 'REVOKED', ocsp(client_cert, status='revoked'))
        check(closed(c1, 5), 'client REVOKED -> session closed')
        check(srv.wait_for('closing the session of CN=operator2', 3, n) is not None, 'log: session closed')

        # Admission refusals.
        n = srv.mark()
        check(admitted(TLS) is None, 'REVOKED client refused at admission')
        check(srv.wait_for('give-up', 3, n) is not None, 'log: give-up on REVOKED')

        for der, what, needle in (
                (ocsp(client_cert, signer='foreign'), 'VALID signed by another CA',
                 'no certificate status in time'),
                (ocsp(client_cert, for_cert=server_cert), 'OCSP response about another certificate',
                 'no certificate status in time'),
                (ocsp(client_cert, age_minutes=120), 'stale OCSP response', 'give-up')):
            fake.set(CLIENT_PV, 'VALID', der)
            time.sleep(0.3)
            n = srv.mark()
            t0 = time.time()
            check(admitted(TLS) is None, '%s: refused' % what)
            check(srv.wait_for(needle, 5, n) is not None, '%s: log %r' % (what, needle))
            if needle == 'no certificate status in time':
                check(time.time() - t0 >= 2.5, '%s: waited for a signed status first' % what)

        # Back to GOOD: admitted.
        fake.set(CLIENT_PV, 'VALID', ocsp(client_cert))
        time.sleep(0.5)
        c2 = admitted(TLS)
        check(c2 is not None, 'client admitted again once GOOD')
        sid2 = c2.channel('SPVA:AO') if c2 else None

        # Own certificate UNKNOWN: TLS not offered, sessions paused.
        n = srv.mark()
        fake.set(SERVER_PV, 'PENDING')
        check(srv.wait_for('TLS not offered, TLS sessions paused', 5, n) is not None,
              'own UNKNOWN -> TLS not offered')
        check(search(UDP, ['tls', 'tcp']) == ('tcp', BASE), 'own UNKNOWN: search answers tcp')
        check(admitted(TLS) is None, 'own UNKNOWN: new TLS connection refused')
        if c2:
            check(get_value(c2, sid2, 2) is None, 'own UNKNOWN: existing session paused')

        n = srv.mark()
        fake.set(SERVER_PV, 'VALID', ocsp(server_cert))
        check(srv.wait_for('GOOD: TLS offered', 5, n) is not None, 'own GOOD again -> TLS offered')
        check(search(UDP, ['tls', 'tcp']) == ('tls', TLS), 'own GOOD again: search answers tls')
        if c2:
            wake(c2)
            try:
                c2.expect(0x0A, deadline=time.time() + 5)
                check(True, 'own GOOD again: held GET answered')
            except socket.timeout:
                check(False, 'own GOOD again: held GET answered')

        # Own certificate REVOKED: TLS off for good.
        n = srv.mark()
        fake.set(SERVER_PV, 'REVOKED', ocsp(server_cert, status='revoked'))
        check(srv.wait_for('TLS switched off', 5, n) is not None, 'own REVOKED -> TLS switched off')
        if c2:
            check(closed(c2, 5), 'own REVOKED: sessions closed')
        fake.set(SERVER_PV, 'VALID', ocsp(server_cert))
        time.sleep(1.0)
        check(search(UDP, ['tls', 'tcp']) == ('tcp', BASE), 'own REVOKED is final: still tcp')

        c = pv.PVAClient('127.0.0.1', BASE)
        check(abs(c.get(c.channel('SPVA:AO'), 'value')['value'] - 1.5) < 1e-9, 'plain PVA unchanged')
        c.close()
        check(srv.p.poll() is None, 'server still running')
    finally:
        srv.stop()
        fake.stop()
        if failures or os.environ.get("SPVA_SHOW_LOG"):
            print('---- server output (last 60 lines) ----')
            print('\n'.join(srv.text().splitlines()[-60:]))


for attempt in (main,):
    try:
        attempt()
    except Exception as e:  # noqa: BLE001
        import traceback
        traceback.print_exc()
        check(False, 'test stopped: %r' % e)
if failures:
    print('SpvaStatusTest: FAIL (%d of %d checks)' % (len(failures), checks[0]))
    sys.exit(1)
print('SpvaStatusTest: PASS (%d checks: own-certificate gate, client admission and give-up, '
      'OCSP signature/identity/freshness, pause and resume, revocation, plain PVA unchanged)'
      % checks[0])
