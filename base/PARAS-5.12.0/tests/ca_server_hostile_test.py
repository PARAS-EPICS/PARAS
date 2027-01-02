#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
The Channel Access server (CA/CAServer.cpp) against a misbehaving client:
requests a correct client does not send, so that the server's error paths run
(MC/DC). One IOC (CAServerDemo or CAPVAServerDemo on tests/db/ca_e2e.db), with
tracing on (catrace 1) and EPICS_CA_MAX_ARRAY_BYTES small enough to refuse
the waveform; after every group the IOC must still answer a normal read.

    python3 tests/ca_server_hostile_test.py <IOC with CA> <support.dbd>

Covered: a client that never sends VERSION (the version taken from
CREATE_CHAN, or not at all), an old client (4.11: a count of 0 is refused);
HOST_NAME/CLIENT_NAME after the first channel (ignored, traced); names
without NUL; CREATE_CHAN for unknown names; READ_NOTIFY and the deprecated
READ with bad types, bad counts and arrays larger than the limit; EVENT_ADD
with a bad type, a bad count, an unknown channel; EVENT_CANCEL and
CLEAR_CHANNEL for unknown IDs; TCP name searches (known, unknown, DO_REPLY);
READ_SYNC, EVENTS_OFF/ON, ECHO; unknown commands.
Ports: PARAS_CA_HOSTILE_PORT_BASE (default 34064).
"""
import os
import socket
import struct
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'tools'))
import ca_client as ca  # noqa: E402

ioc, dbd = sys.argv[1:3]
PORT = int(os.environ.get('PARAS_CA_HOSTILE_PORT_BASE', '34064'))
failures, checks = [], [0]
C = ca.CMD
READ, READ_NOTIFY, READ_SYNC, EVENTS_OFF, EVENTS_ON = 3, 15, 10, 8, 9
ECA_BADTYPE, ECA_BADCOUNT, ECA_TOLARGE = 114, 176, 72


def check(cond, what):
    checks[0] += 1
    if not cond:
        failures.append(what)
        print('FAIL:', what)


class Raw:
    """A CA TCP connection that sends exactly what it is told."""

    def __init__(self, version=ca.CA_MINOR, names=True):
        self.s = socket.create_connection(('127.0.0.1', PORT), timeout=3.0)
        self.s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.buf = b''
        if version is not None:
            self.send(C['VERSION'], 0, 0, version, 0, 0)
        if names:
            self.send(C['HOST_NAME'], 0, 0, 0, 0, 0, ca.cstr('hostile'))
            self.send(C['CLIENT_NAME'], 0, 0, 0, 0, 0, ca.cstr('tester'))

    def send(self, cmd, _size, dtype, count, p1, p2, payload=b''):
        self.s.sendall(ca.header(cmd, len(payload), dtype, count, p1, p2) + payload)

    def recv(self, match, timeout=3.0):
        """The first message matching match(cmd, dtype, count, p1, p2)."""
        end = time.time() + timeout
        while True:
            while len(self.buf) >= 16:
                cmd, size, dtype, count, p1, p2 = struct.unpack_from('>HHHHII', self.buf, 0)
                head = 16
                if size == 0xFFFF:
                    size, count = struct.unpack_from('>II', self.buf, 16)
                    head = 24
                if len(self.buf) < head + size:
                    break
                body = self.buf[head:head + size]
                self.buf = self.buf[head + size:]
                if match(cmd, dtype, count, p1, p2):
                    return cmd, dtype, count, p1, p2, body
            left = end - time.time()
            if left <= 0:
                return None
            self.s.settimeout(left)
            try:
                chunk = self.s.recv(65536)
            except socket.timeout:
                return None
            if not chunk:
                return None
            self.buf += chunk

    def create(self, name, cid, p2=ca.CA_MINOR, payload=None):
        self.send(C['CREATE_CHAN'], 0, 0, 0, cid, p2, ca.cstr(name) if payload is None else payload)
        r = self.recv(lambda c, t, n, a, b: c in (C['CREATE_CHAN'], C['CREATE_CH_FAIL']) and a == cid)
        if r is None or r[0] != C['CREATE_CHAN']:
            return None
        return r[4], r[1], r[2]   # sid, native type, count

    def close(self):
        self.s.close()


def alive(what):
    try:
        c = ca.CAClient('127.0.0.1', PORT, timeout=3.0).open()
        ch = c.connect('XP:AO')
        c.get(ch, ca.DBR_DOUBLE)
        c.close()
        check(True, what)
    except Exception as e:  # noqa: BLE001
        check(False, '%s (%s)' % (what, e))


def version_tests():
    # No VERSION: the minor version comes from CREATE_CHAN's parameter 2.
    r = Raw(version=None)
    ch = r.create('XP:AO', 1, p2=12)
    check(ch is not None, 'no VERSION: CREATE_CHAN with the version in parameter 2')
    # Names after the first channel: ignored (and traced), not a crash.
    r.send(C['HOST_NAME'], 0, 0, 0, 0, 0, ca.cstr('late-host'))
    r.send(C['CLIENT_NAME'], 0, 0, 0, 0, 0, b'x' * 8)          # no NUL
    r.close()
    # No VERSION and no version in CREATE_CHAN: an old client; count 0 refused.
    r = Raw(version=None, names=False)
    ch = r.create('CA:WF', 2, p2=0)
    check(ch is not None, 'no version at all: channel created')
    if ch:
        sid = ch[0]
        r.send(READ_NOTIFY, 0, ca.DBR_DOUBLE, 0, sid, 10)
        m = r.recv(lambda c, t, n, a, b: c == READ_NOTIFY and b == 10)
        check(m is not None and m[3] == ECA_BADCOUNT, 'old client: READ_NOTIFY count 0 refused (ECA_BADCOUNT)')
        r.send(C['EVENT_ADD'], 0, ca.DBR_DOUBLE, 0, sid, 11, b'\0' * 16)
        m = r.recv(lambda c, t, n, a, b: c == C['ERROR'])
        check(m is not None, 'old client: EVENT_ADD count 0 refused (ERROR)')
    r.close()
    # A 4.11 client: count 0 refused too.
    r = Raw(version=11)
    ch = r.create('CA:WF', 3)
    if ch:
        r.send(READ_NOTIFY, 0, ca.DBR_DOUBLE, 0, ch[0], 12)
        m = r.recv(lambda c, t, n, a, b: c == READ_NOTIFY and b == 12)
        check(m is not None and m[3] == ECA_BADCOUNT, 'CA 4.11: READ_NOTIFY count 0 refused')
    r.close()
    # Names without NUL; a name longer than any record.
    r = Raw(names=False)
    r.send(C['HOST_NAME'], 0, 0, 0, 0, 0, b'h' * 16)
    check(r.create('NO:SUCH:PV', 4) is None, 'CREATE_CHAN for an unknown name: CREATE_CH_FAIL')
    check(r.create('', 5, payload=b'X' * 16) is None, 'CREATE_CHAN with a name without NUL: CREATE_CH_FAIL')
    check(r.create('', 6, payload=b'') is None, 'CREATE_CHAN without a name: CREATE_CH_FAIL')
    r.close()
    alive('IOC answers after version and name tests')


def read_tests():
    r = Raw()
    ao, wf = r.create('XP:AO', 1), r.create('CA:WF', 2)
    check(ao is not None and wf is not None, 'channels created')
    if not (ao and wf):
        return
    io = 100
    for label, cmd, dtype, count, sid, want in [
            ('READ_NOTIFY bad type', READ_NOTIFY, 99, 1, ao[0], ECA_BADTYPE),
            ('READ_NOTIFY count beyond the channel', READ_NOTIFY, ca.DBR_DOUBLE, 1000, ao[0], ECA_BADCOUNT),
            ('READ_NOTIFY array over EPICS_CA_MAX_ARRAY_BYTES', READ_NOTIFY, ca.DBR_DOUBLE, 8, wf[0], ECA_TOLARGE),
            ('READ_NOTIFY good', READ_NOTIFY, ca.DBR_DOUBLE, 1, ao[0], ca.ECA_NORMAL)]:
        r.send(cmd, 0, dtype, count, sid, io)
        m = r.recv(lambda c, t, n, a, b, io=io: c == cmd and b == io)
        check(m is not None and m[3] == want, label)
        io += 1
    # Deprecated READ: data on success, ERROR on failure.
    r.send(READ, 0, ca.DBR_DOUBLE, 1, ao[0], io)
    m = r.recv(lambda c, t, n, a, b: c == READ and b == io)
    check(m is not None, 'READ (deprecated) answered with data')
    r.send(READ, 0, 99, 1, ao[0], io + 1)
    m = r.recv(lambda c, t, n, a, b: c == C['ERROR'])
    check(m is not None, 'READ (deprecated) with a bad type answered with ERROR')
    # Unknown channel IDs.
    r.send(READ_NOTIFY, 0, ca.DBR_DOUBLE, 1, 0xBEEF, io + 2)
    check(r.recv(lambda c, t, n, a, b: c in (READ_NOTIFY, C['ERROR'])) is not None, 'READ_NOTIFY on an unknown channel refused')
    r.send(C['WRITE_NOTIFY'], 0, ca.DBR_DOUBLE, 1, 0xBEEF, io + 3, struct.pack('>d', 1.0))
    check(r.recv(lambda c, t, n, a, b: c in (C['WRITE_NOTIFY'], C['ERROR'])) is not None, 'WRITE_NOTIFY on an unknown channel refused')
    r.close()
    alive('IOC answers after read tests')


def event_tests():
    r = Raw()
    ao, wf = r.create('XP:AO', 1), r.create('CA:WF', 2)
    if not (ao and wf):
        check(False, 'channels for event tests')
        return
    body = struct.pack('>fffHH', 0, 0, 0, ca.DBE_VALUE | ca.DBE_ALARM, 0)
    r.send(C['EVENT_ADD'], 0, 99, 1, ao[0], 50, body)
    check(r.recv(lambda c, t, n, a, b: c == C['ERROR']) is not None, 'EVENT_ADD with a bad type refused')
    r.send(C['EVENT_ADD'], 0, ca.DBR_DOUBLE, 1000, ao[0], 51, body)
    check(r.recv(lambda c, t, n, a, b: c == C['ERROR']) is not None, 'EVENT_ADD with a bad count refused')
    r.send(C['EVENT_ADD'], 0, ca.DBR_DOUBLE, 1, 0xBEEF, 52, body)
    check(r.recv(lambda c, t, n, a, b: c == C['ERROR']) is not None, 'EVENT_ADD on an unknown channel refused')
    # Too large for EPICS_CA_MAX_ARRAY_BYTES: the update carries ECA_TOLARGE.
    r.send(C['EVENT_ADD'], 0, ca.DBR_DOUBLE, 8, wf[0], 53, body)
    m = r.recv(lambda c, t, n, a, b: c == C['EVENT_ADD'] and b == 53)
    check(m is not None and m[3] == ECA_TOLARGE, 'monitor of an array over the limit: ECA_TOLARGE')
    r.send(C['EVENT_ADD'], 0, ca.DBR_DOUBLE, 1, ao[0], 54, body)
    m = r.recv(lambda c, t, n, a, b: c == C['EVENT_ADD'] and b == 54)
    check(m is not None and m[3] == ca.ECA_NORMAL, 'monitor: first update')
    # Flow control, a sync read, echo, an unknown command.
    r.send(EVENTS_OFF, 0, 0, 0, 0, 0)
    r.send(EVENTS_ON, 0, 0, 0, 0, 0)
    r.send(READ_SYNC, 0, 0, 0, 0, 0)
    r.send(C['ECHO'], 0, 0, 0, 0, 0)
    check(r.recv(lambda c, t, n, a, b: c == C['ECHO']) is not None, 'ECHO answered')
    r.send(200, 0, 0, 0, 0, 0)
    # Cancels and clears for unknown IDs; then the real ones.
    r.send(C['EVENT_CANCEL'], 0, ca.DBR_DOUBLE, 1, ao[0], 9999)
    r.send(C['EVENT_CANCEL'], 0, ca.DBR_DOUBLE, 1, 0xBEEF, 54)
    r.send(C['CLEAR_CHANNEL'], 0, 0, 0, 0xBEEF, 77)
    r.send(C['EVENT_CANCEL'], 0, ca.DBR_DOUBLE, 1, ao[0], 54)
    # The confirmation: EVENT_ADD with no payload (the count echoes the request).
    m = r.recv(lambda c, t, n, a, b: c == C['EVENT_ADD'] and b == 54)
    while m is not None and m[5]:
        m = r.recv(lambda c, t, n, a, b: c == C['EVENT_ADD'] and b == 54)
    check(m is not None and not m[5], 'EVENT_CANCEL confirmed')
    r.send(C['CLEAR_CHANNEL'], 0, 0, 0, ao[0], 1)
    check(r.recv(lambda c, t, n, a, b: c == C['CLEAR_CHANNEL']) is not None, 'CLEAR_CHANNEL confirmed')
    r.close()
    alive('IOC answers after event tests')


def search_tests():
    # Name searches over TCP (CA 4.12 name servers).
    r = Raw()
    r.send(C['SEARCH'], 0, ca.DONT_REPLY, ca.CA_MINOR, 21, 21, ca.cstr('XP:AO'))
    check(r.recv(lambda c, t, n, a, b: c == C['SEARCH'] and b == 21) is not None, 'TCP search for a known name answered')
    r.send(C['SEARCH'], 0, ca.DO_REPLY, ca.CA_MINOR, 22, 22, ca.cstr('NO:SUCH:PV'))
    check(r.recv(lambda c, t, n, a, b: c == ca.CMD.get('NOT_FOUND', 14) and a == 22) is not None,
          'TCP search for an unknown name with DO_REPLY: NOT_FOUND')
    r.send(C['SEARCH'], 0, ca.DONT_REPLY, ca.CA_MINOR, 23, 23, ca.cstr('NO:SUCH:PV'))
    r.send(C['SEARCH'], 0, ca.DONT_REPLY, ca.CA_MINOR, 24, 24, b'')
    r.close()
    # UDP: a datagram cut short, a search without a name.
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    u.sendto(ca.header(C['VERSION'], 0, 0, ca.CA_MINOR, 0, 0)[:10], ('127.0.0.1', PORT))
    u.sendto(ca.header(C['SEARCH'], 0, ca.DO_REPLY, ca.CA_MINOR, 9, 9), ('127.0.0.1', PORT))
    u.sendto(ca.header(C['SEARCH'], 8, ca.DO_REPLY, ca.CA_MINOR, 9, 9) + b'X' * 8, ('127.0.0.1', PORT))
    u.close()
    alive('IOC answers after search tests')


def main():
    env = dict(os.environ, EPICS_CA_SERVER_PORT=str(PORT), EPICS_CA_REPEATER_PORT=str(PORT + 1),
               EPICS_PVA_SERVER_PORT=str(PORT + 11), EPICS_PVA_BROADCAST_PORT=str(PORT + 12),
               EPICS_CA_MAX_ARRAY_BYTES='40',
               EPICS_PVAS_BROADCAST_PORT='99999', EPICS_PVAS_BEACON_ADDR_LIST='127.0.0.1')   # invalid port: the default
    p = subprocess.Popen([ioc, os.path.join(HERE, 'db', 'ca_e2e.db'), dbd], stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env)
    time.sleep(2.0)
    try:
        p.stdin.write('catrace 1\n')
        p.stdin.flush()
        version_tests()
        read_tests()
        event_tests()
        search_tests()
        check(p.poll() is None, 'IOC still running')
    finally:
        try:
            p.stdin.write('catrace 0\nexit\n')
            p.stdin.flush()
            out = p.communicate(timeout=10)[0]
        except Exception:  # noqa: BLE001
            p.kill()
            out = p.communicate()[0]
    check(p.returncode is not None and p.returncode >= 0, 'IOC exits cleanly (no crash)')
    check('CA trace' in out, 'catrace output present')
    if failures:
        print('CAServerHostileTest: FAIL (%d of %d checks)' % (len(failures), checks[0]))
        print(out[-2500:])
        sys.exit(1)
    print('CAServerHostileTest: PASS (%d checks: missing and old client versions, late names, unknown and '
          'unterminated names, bad types and counts, arrays over EPICS_CA_MAX_ARRAY_BYTES, deprecated READ, '
          'unknown channel and subscription IDs, TCP name searches; the IOC keeps serving)' % checks[0])


main()
