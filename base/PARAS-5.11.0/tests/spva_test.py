#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
Secure PVA (PARAS_PROTO_SPVA) end to end: PVAServerDemo built with SPVA, and
TLS 1.3 clients made with Python's ssl module speaking pvAccess through
tools/pva_client.py.

    python3 tests/spva_test.py <PVAServerDemo> <support.dbd>

Covered (SPVA spec sections in brackets):
  Discovery     UDP search ["tls","tcp"] -> "tls" + TLS port, ["tcp"] -> "tcp"
                + plain port, ["tls"] alone; TCP search over a TLS session [12]
  Transport     TLS 1.3 only (a TLS 1.2 client is refused) [3.1]; server chain
                (leaf + issuing CA) verifies against the root alone [4.6]; a
                plain PVA client on the TLS port; a client that never starts
                the handshake times out without holding up other clients
  Client certs  required by default: none, foreign CA, expired, serverAuth
                only, no extended key usage -> refused [4.2, 4.6, 5.1]
                optional mode: no certificate -> anonymous over TLS, "x509"
                without a certificate -> CONNECTION_VALIDATED error [5.2, 6.1]
  Validation    "x509" offered last (PVXS clients take the last usable method);
                x509 / ca / anonymous identities in the
                audit log [5.2, 5.3, 11.1]
  PVA over TLS  GET, PUT, a 480 kB array both ways, a monitor written by the
                sender task while the receive thread answers GETs
  Cert status   with no status service reachable, a client certificate with
                an SPvaCertStatusURI is refused when the admission wait ends,
                and a server certificate with one keeps TLS off; with
                no_revocation_check both are used unwatched [4.3, 7]
                (the status handling itself: tests/spva_status_test.py)
  Keychain      bad password, trust-only file, client-only certificate, own
                certificate with a status PV: TLS off and plain PVA still
                served; EPICS_PVAS_TLS_STOP_IF_NO_CERT=YES: server stops
  Plain PVA     unchanged on its own port next to TLS
Mbed TLS build (PARAS_SPVA_BACKEND=mbedtls, the boards' TLS): the same
tests with the PKCS#12 keychains converted to PEM (one .pem file each;
server_nopw also as a key.pem/cert.pem/ca.pem folder). That build has no
certificate status: a certificate with a status PV is used unwatched (and
logged so); the reasons in the log are Mbed TLS's own words.
Ports: PARAS_SPVA_PORT_BASE (default 21100, below the ephemeral port range); each server uses base + 10*k.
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
import make_test_pki  # noqa: E402
import pva_client as pv  # noqa: E402

ioc, dbd = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
DB = os.path.join(HERE, 'db', 'spva_test.db')
BASE = int(os.environ.get('PARAS_SPVA_PORT_BASE', '21100'))
PKI = tempfile.mkdtemp(prefix='paras-spva-pki-')
failures, checks = [], [0]
MBED = os.environ.get('PARAS_SPVA_BACKEND') == 'mbedtls'


def check(cond, what):
    checks[0] += 1
    if not cond:
        failures.append(what)
        print('FAIL:', what)


def pki(name):
    return os.path.join(PKI, name)


# ---- Servers -------------------------------------------------------------------
class Server:
    """One PVAServerDemo with its own ports: plain TCP base, UDP base+1,
    TLS base+2."""

    def __init__(self, slot, keychain='server.p12', password=True, options=None, extra=None):
        self.base = BASE + 10 * slot
        self.tcp, self.udp, self.tls = self.base, self.base + 1, self.base + 2
        env = dict(os.environ, EPICS_PVA_SERVER_PORT=str(self.tcp),
                   EPICS_PVA_BROADCAST_PORT=str(self.udp),
                   EPICS_PVAS_BROADCAST_PORT=str(self.base + 3),
                   EPICS_PVAS_BEACON_ADDR_LIST='127.0.0.1',
                   EPICS_PVAS_TLS_PORT=str(self.tls),
                   # No status service here: status PVs are never answered.
                   EPICS_PVA_ADDR_LIST='127.0.0.1:%d' % (self.base + 9),
                   EPICS_PVA_AUTO_ADDR_LIST='NO',
                   PARAS_SPVA_ADMISSION_WAIT_MS='1000')
        for k in list(env):
            if k.startswith('EPICS_PVA_TLS_') or k.startswith('EPICS_PVAS_TLS_') and k != 'EPICS_PVAS_TLS_PORT':
                del env[k]
        if keychain:
            if MBED:
                keychain = 'server_nopw.d' if keychain == 'server_nopw.p12' else keychain.replace('.p12', '.pem')
            env['EPICS_PVAS_TLS_KEYCHAIN'] = pki(keychain)
        if password:
            env['EPICS_PVAS_TLS_KEYCHAIN_PWD_FILE'] = pki('server.pwd')
        if options:
            env['EPICS_PVAS_TLS_OPTIONS'] = options
        env.update(extra or {})
        self.p = subprocess.Popen([ioc, DB, dbd], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, universal_newlines=True, env=env, cwd=HERE)
        self.out = None
        # Up to 20 s: `make -j test` runs many servers and builds at once.
        deadline = time.time() + 20
        self.up = False
        while time.time() < deadline and self.p.poll() is None:
            try:
                socket.create_connection(('127.0.0.1', self.tcp), timeout=0.2).close()
                self.up = True
                break
            except OSError:
                time.sleep(0.1)
        time.sleep(0.2)

    def stop(self):
        if self.out is None:
            try:
                self.p.stdin.write('exit\n')
                self.p.stdin.flush()
                self.out = self.p.communicate(timeout=10)[0]
            except Exception:  # noqa: BLE001
                self.p.kill()
                self.out = self.p.communicate()[0]
            # PARAS_SPVA_LOG_DIR=<dir>: keep each server's output (server-<port>.log).
            if os.environ.get('PARAS_SPVA_LOG_DIR'):
                with open(os.path.join(os.environ['PARAS_SPVA_LOG_DIR'], 'server-%d.log' % self.base), 'w') as f:
                    f.write(self.out)
        return self.out


# ---- TLS + PVA clients -----------------------------------------------------------
def tls_socket(port, client=None, tls12=False, timeout=3.0):
    """TLS client socket; `client` names a certificate (client.crt/.key)."""
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    ctx.check_hostname = False                 # SPVA: IP based, no SNI (3.6)
    ctx.load_verify_locations(pki('root.pem'))
    version = ssl.TLSVersion.TLSv1_2 if tls12 else ssl.TLSVersion.TLSv1_3
    ctx.minimum_version = ctx.maximum_version = version
    if client:
        ctx.load_cert_chain(pki(client + '.crt'), pki(client + '.key'))
    raw = socket.create_connection(('127.0.0.1', port), timeout=timeout)
    return ctx.wrap_socket(raw, server_hostname=None)


def ca_auth(user):
    """auth data for "ca": structure {string user; string host}."""
    return (b'\x80' + pv.pstr('') + pv.size(2) + pv.pstr('user') + b'\x60' +
            pv.pstr('host') + b'\x60' + pv.pstr(user) + pv.pstr('testhost'))


def pvxs_choice(offered, is_tls):
    """The method a PVXS SPVA client selects (clientconn.cpp,
    handle_CONNECTION_VALIDATION): the list is in increasing priority and the
    last usable entry wins; "ca" always, "anonymous" unless "ca" was already
    chosen, "x509" only over TLS."""
    selected = ''
    for m in offered:
        if m == 'ca' or (m == 'anonymous' and selected != 'ca'):
            selected = m
        elif is_tls and m == 'x509':
            selected = m
    return selected or 'anonymous'


class SpvaClient(pv.PVAClient):
    """pva_client.PVAClient over a given (TLS) socket, with the method to
    select in the connection validation."""

    def __init__(self, sock, method='x509', user='op'):
        self.s = sock
        self.buf = b''
        self.pending = []
        self.next_id = 0x100
        p = self.expect(0x01)
        n, i = pv.rsize(p, 6)
        self.offered = []
        for _ in range(n):
            m, i = pv.rstr(p, i)
            self.offered.append(m)
        if method == 'pvxs':
            method = pvxs_choice(self.offered, isinstance(sock, ssl.SSLSocket))
        self.method = method
        auth = ca_auth(user) if method == 'ca' else b'\xff'
        self.send(0x01, struct.pack('<IHH', 16384, 0x7fff, 0) + pv.pstr(method) + auth)
        p = self.expect(0x09)
        self.validated = p[0] == 0xFF
        self.error = '' if self.validated else pv.rstr(p, 1)[0]


def refused(sock):
    """True when the server ends a TLS session before any PVA data."""
    try:
        return sock.recv(64) == b''
    except (ssl.SSLError, OSError):
        return True
    finally:
        sock.close()


def put_array(c, sid, values):
    ioid = c._id()
    c.req(0x0B, sid, ioid, 0x08, pv.pvreq('value'))
    c.expect(0x0B, ioid)
    data = struct.pack('<%dd' % len(values), *values)
    c.req(0x0B, sid, ioid, 0x00, pv.size(1) + bytes([0x02]) + pv.size(len(values)) + data)
    ok, _ = pv.status(c.expect(0x0B, ioid, deadline=time.time() + 10), 5)
    return ok


# ---- Discovery -------------------------------------------------------------------
def search(udp_port, protocols, name='SPVA:AO'):
    """(protocol, port) of the reply to a unicast UDP search, or None."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(('127.0.0.1', 0))
    s.settimeout(1.5)
    my_port = s.getsockname()[1]
    body = struct.pack('<IB3x', 0x5151, 0x81) + b'\0' * 10 + b'\xff\xff' + bytes([127, 0, 0, 1])
    body += struct.pack('<H', my_port) + pv.size(len(protocols)) + b''.join(pv.pstr(x) for x in protocols)
    body += struct.pack('<H', 1) + struct.pack('<I', 7) + pv.pstr(name)
    s.sendto(struct.pack('<BBBBI', 0xCA, 2, 0, 0x03, len(body)) + body, ('127.0.0.1', udp_port))
    try:
        data, _ = s.recvfrom(1500)
    except socket.timeout:
        return None
    finally:
        s.close()
    p = data[8:]
    order = '>' if data[2] & 0x80 else '<'     # PARAS answers UDP searches big-endian
    port = struct.unpack_from(order + 'H', p, 12 + 4 + 16)[0]
    proto, _ = pv.rstr(p, 12 + 4 + 16 + 2)
    return proto, port


def tcp_search(c, protocols, name='SPVA:AO'):
    """SEARCH over an established connection (name-server use)."""
    body = struct.pack('<IB3x', 0x6161, 0x01) + b'\0' * 16 + struct.pack('<H', 0)
    body += pv.size(len(protocols)) + b''.join(pv.pstr(x) for x in protocols)
    body += struct.pack('<H', 1) + struct.pack('<I', 9) + pv.pstr(name)
    c.send(0x03, body)
    p = c.expect(0x04, deadline=time.time() + 3)
    port = struct.unpack_from('<H', p, 12 + 4 + 16)[0]
    return pv.rstr(p, 12 + 4 + 16 + 2)[0], port


# ---- Groups of checks ------------------------------------------------------------------
def main_server_tests():
    srv = Server(0)
    if not srv.up:
        check(False, 'server started (output: %r)' % srv.stop()[-1500:])
        return ''
    try:
        # Plain PVA beside TLS: unchanged.
        c = pv.PVAClient('127.0.0.1', srv.tcp)
        check(abs(c.get(c.channel('SPVA:AO'), 'value')['value'] - 1.5) < 1e-9, 'plain PVA GET next to TLS')
        c.close()

        check(search(srv.udp, ['tls', 'tcp']) == ('tls', srv.tls), 'search tls,tcp -> tls + TLS port')
        check(search(srv.udp, ['tcp']) == ('tcp', srv.tcp), 'search tcp -> tcp + plain port')
        check(search(srv.udp, ['tls']) == ('tls', srv.tls), 'search tls only -> tls')
        check(search(srv.udp, ['tls'], 'NO:SUCH:PV') is None, 'search for an unknown PV: no reply')

        # x509 client: GET, PUT, arrays, monitor, TCP search.
        c = SpvaClient(tls_socket(srv.tls, 'client'))
        check(c.offered == ['anonymous', 'ca', 'x509'],
              'x509 offered last, where PVXS clients look (got %r)' % c.offered)
        check(c.validated, 'x509 client validated')
        sid = c.channel('SPVA:AO')
        check(abs(c.get(sid, 'value')['value'] - 1.5) < 1e-9, 'GET over TLS')
        check(c.put_double(sid, 4.25) is True, 'PUT over TLS')
        check(abs(c.get(sid, 'value')['value'] - 4.25) < 1e-9, 'PUT value read back over TLS')

        big = c.channel('SPVA:BIG')
        values = [float(k % 977) * 0.5 for k in range(60000)]
        check(put_array(c, big, values) is True, 'PUT of a 480 kB array over TLS')
        got = c.get(big, 'value')['value']
        check(len(got) == len(values) and got[:5] == values[:5] and got[-1] == values[-1],
              'GET of a 480 kB array over TLS (%d elements)' % len(got))

        check(tcp_search(c, ['tls', 'tcp']) == ('tls', srv.tls), 'TCP search for tls -> TLS port')
        check(tcp_search(c, ['tcp']) == ('tcp', srv.tcp), 'TCP search for tcp -> plain port')

        # Monitor sender and receive thread on one TLS session.
        scanned = c.channel('SPVA:SCANNED')
        m = c.monitor(scanned)
        updates = gets = 0
        end = time.time() + 2.0
        while time.time() < end:
            if c.next_update(m, timeout=1.0) is not None:
                updates += 1
            if abs(c.get(sid, 'value')['value'] - 4.25) < 1e-9:
                gets += 1
        check(updates >= 10 and gets >= 10,
              'monitor updates and GETs interleaved on one TLS session (%d updates, %d GETs)' % (updates, gets))
        c.close()

        # A client choosing as PVXS does ends up on x509.
        c = SpvaClient(tls_socket(srv.tls, 'client'), method='pvxs')
        check(c.method == 'x509' and c.validated, 'PVXS-style client selects x509 (got %r)' % c.method)
        c.close()

        c = SpvaClient(tls_socket(srv.tls, 'client'), method='ca', user='alice')
        check(c.validated, '"ca" selected over TLS: validated')
        c.close()

        # Refusals (client certificate required).
        check(refused(tls_socket(srv.tls)), 'no client certificate: refused')
        for name in ('client_foreign', 'client_expired', 'client_serverauth', 'client_noeku') + \
                (() if MBED else ('client_status',)):
            try:
                s = tls_socket(srv.tls, name)
            except (ssl.SSLError, OSError):
                check(True, name + ': refused')
                continue
            check(refused(s), name + ': refused')
        try:
            tls_socket(srv.tls, 'client', tls12=True).close()
            check(False, 'TLS 1.2 client refused')
        except (ssl.SSLError, OSError):
            check(True, 'TLS 1.2 client refused')

        plain_on_tls = pv.PVAClient.__new__(pv.PVAClient)
        s = socket.create_connection(('127.0.0.1', srv.tls), timeout=3)
        s.sendall(pv.frame(0x01, struct.pack('<IHH', 16384, 0x7fff, 0) + pv.pstr('anonymous')))
        check(refused(s), 'plain PVA client on the TLS port: closed')
        del plain_on_tls

        # A silent client does not block others; it times out on its own.
        silent = socket.create_connection(('127.0.0.1', srv.tls), timeout=8)
        c = SpvaClient(tls_socket(srv.tls, 'client'))
        check(c.validated, 'second client served while another has not started its handshake')
        c.close()
        if MBED:
            c = SpvaClient(tls_socket(srv.tls, 'client_status'))
            check(c.validated, 'Mbed TLS build: certificate with a status PV used unwatched')
            c.close()
        silent.settimeout(8)
        t0 = time.time()
        try:
            silent.recv(10)
        except OSError:
            pass
        check(time.time() - t0 < 7.5, 'silent client dropped after the handshake timeout')
        silent.close()
        check(srv.p.poll() is None, 'server still running')
    finally:
        out = srv.stop()
    reasons = (
            ('peer did not return a certificate', 'reason: no certificate'),
            ('unable to get local issuer certificate', 'reason: foreign CA'),
            ('certificate has expired', 'reason: expired'),
            ('no certificate status in time', 'reason: status PV never answered'),
            ('unsupported protocol', 'reason: TLS 1.2'))
    if MBED:
        reasons = (
            ('peer did not return a certificate', 'reason: no certificate'),
            ('not correctly signed by the trusted CA', 'reason: foreign CA'),
            ('validity has expired', 'reason: expired'),
            ('unsupported protocol', 'reason: TLS 1.2'))
    for text, what in (
            ('SPVA: TLS on port %d as CN=paras-gw, O=TIFR, OU=CONTROLS' % srv.tls, 'start-up line'),
            ('SPVA: client authenticated: x509 CN=operator1, O=TIFR, OU=LINAC from 127.0.0.1', 'x509 audit line'),
            ("SPVA: client authenticated: ca user 'alice' from 127.0.0.1 (TLS)", 'ca audit line'),
            ('not a client certificate (clientAuth missing', 'reason: wrong extended key usage'),
            ('plain PVA client on the TLS port', 'reason: plain client'),
            ('no TLS handshake from the client in time', 'reason: silent client')) + reasons:
        check(text in out, 'log: %s (%r)' % (what, text))
    check(out.count('SPVA: client authenticated: x509 CN=operator1') >= 2,
          'log: explicit and PVXS-style x509 clients both authenticated as x509')
    check(out.count('not a client certificate (clientAuth missing') >= 2,
          'both extended key usage cases refused for it')
    return out


def optional_and_options_tests():
    srv = Server(1, keychain='server_nopw.p12', password=False,
                 options='client_cert=optional no_revocation_check')
    try:
        c = SpvaClient(tls_socket(srv.tls), method='anonymous')
        check(c.offered[:1] == ['anonymous'], 'no certificate: x509 not offered (got %r)' % c.offered)
        check(c.validated, 'optional client certificate: anonymous over TLS')
        check(abs(c.get(c.channel('SPVA:AO'), 'value')['value'] - 1.5) < 1e-9, 'anonymous GET over TLS')
        c.close()

        c = SpvaClient(tls_socket(srv.tls), method='x509')
        check(not c.validated and 'x509' in c.error,
              'x509 without a certificate: CONNECTION_VALIDATED error (%r)' % c.error)
        c.close()

        c = SpvaClient(tls_socket(srv.tls, 'client_status'))
        check(c.validated, 'no_revocation_check: certificate with a status PV accepted')
        c.close()
    finally:
        out = srv.stop()
    check('client certificate optional, no revocation check' in out, 'log: optional mode start-up line')
    check('x509 authentication needs a TLS connection with a client certificate' in out,
          'log: x509 without certificate')


def keychain_tests():
    for slot, (keychain, password, expect) in enumerate((
            ('server.p12', False, 'cannot decrypt keychain'),
            ('server_trustonly.p12', False, 'holds no private key and certificate'),
            ('server_clientonly.p12', False, 'serverAuth missing'),
            ('server_status.p12', False, ('certificate status not checked by this build '
                                          '(this server\'s status PV CERT:STATUS:0badc0de:00000000000000000042'
                                          if MBED else
                                          "TLS offered once the status of this server's certificate "
                                          '(CERT:STATUS:0badc0de:00000000000000000042) is GOOD')),
            ('missing.p12', False, 'cannot open keychain')), start=2):
        srv = Server(slot, keychain=keychain, password=password)
        try:
            c = pv.PVAClient('127.0.0.1', srv.tcp)
            ok = abs(c.get(c.channel('SPVA:AO'), 'value')['value'] - 1.5) < 1e-9
            c.close()
            check(ok, '%s: plain PVA still served' % keychain)
            if MBED and keychain == 'server_status.p12':
                # No certificate status in this build: TLS offered at once.
                check(search(srv.udp, ['tls', 'tcp']) == ('tls', srv.tls), '%s: TLS offered (status unwatched)' % keychain)
            else:
                check(search(srv.udp, ['tls', 'tcp']) == ('tcp', srv.tcp), '%s: searches answered with tcp' % keychain)
        finally:
            out = srv.stop()
        started = keychain == 'server_status.p12'     # TLS set up, waiting for its status
        check(('SPVA: TLS not started' in out) != started and expect in out,
              '%s: reason logged (%r)' % (keychain, expect))

    srv = Server(8, keychain='server_trustonly.p12', password=False,
                 extra={'EPICS_PVAS_TLS_STOP_IF_NO_CERT': 'YES'})
    try:
        srv.p.wait(timeout=5)
    except subprocess.TimeoutExpired:
        pass
    out = srv.stop()
    check(srv.p.returncode not in (None, 0), 'STOP_IF_NO_CERT=YES: server does not start (rc %r)' % srv.p.returncode)
    check('EPICS_PVAS_TLS_STOP_IF_NO_CERT=YES: server not started' in out, 'log: stop reason')

    srv = Server(9, keychain=None, password=False,
                 extra={'EPICS_PVAS_TLS_OPTIONS': 'client_cert=sometimes'})
    try:
        check(search(srv.udp, ['tls', 'tcp']) == ('tcp', srv.tcp), 'no keychain: TLS off, tcp answered')
    finally:
        out = srv.stop()
    check("'client_cert=sometimes' is not supported" in out, 'log: unknown TLS option')


def p12_to_pem():
    """Mbed TLS reads PEM only: every <name>.p12 also as <name>.pem (key,
    own certificate, CA certificates; server.pem's key encrypted with the
    server.pwd password), and server_nopw as a folder."""
    from cryptography.hazmat.primitives import serialization
    from cryptography.hazmat.primitives.serialization import pkcs12
    with open(pki('server.pwd'), 'rb') as f:
        password = f.read().strip()
    for fname in os.listdir(PKI):
        if not fname.endswith('.p12'):
            continue
        stem = fname[:-4]
        with open(pki(fname), 'rb') as f:
            data = f.read()
        try:
            key, cert, cas = pkcs12.load_key_and_certificates(data, None)
            secret = None
        except ValueError:
            key, cert, cas = pkcs12.load_key_and_certificates(data, password)
            secret = password
        enc = (serialization.BestAvailableEncryption(secret) if secret
               else serialization.NoEncryption())
        key_pem = key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                    enc) if key is not None else b''
        pem = lambda c: c.public_bytes(serialization.Encoding.PEM)  # noqa: E731
        cert_pem = pem(cert) if cert is not None else b''
        ca_pem = b''.join(pem(c) for c in (cas or []))
        with open(pki(stem + '.pem'), 'wb') as f:
            f.write(key_pem + cert_pem + ca_pem)
        if stem == 'server_nopw':
            os.makedirs(pki('server_nopw.d'), exist_ok=True)
            for part, text in (('key.pem', key_pem), ('cert.pem', cert_pem), ('ca.pem', ca_pem)):
                with open(os.path.join(pki('server_nopw.d'), part), 'wb') as f:
                    f.write(text)


def main():
    # PARAS_SPVA_SINGLE_LEVEL=1: certificates straight from the root (PVACMS
    # style), otherwise root -> issuing CA -> leaf.
    make_test_pki.main(PKI, single_level=os.environ.get('PARAS_SPVA_SINGLE_LEVEL') == '1')
    if MBED:
        p12_to_pem()
    for group in (main_server_tests, optional_and_options_tests, keychain_tests):
        try:
            group()
        except Exception as e:  # noqa: BLE001  (report it, run the other groups)
            check(False, '%s stopped: %r' % (group.__name__, e))
    if failures:
        print('SpvaTest: FAIL (%d of %d checks)' % (len(failures), checks[0]))
        sys.exit(1)
    print('SpvaTest: PASS (%d checks: discovery, TLS 1.3 profile, client certificate checks, x509/ca/'
          'anonymous identities, PVA GET/PUT/arrays/monitors over TLS, cert-status refusal, keychain '
          'errors, plain PVA unchanged)' % checks[0])


main()
