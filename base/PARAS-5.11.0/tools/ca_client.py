# SPDX-License-Identifier: LicenseRef-PARAS
"""
Minimal Channel Access client for testing PARAS (no EPICS install needed).

Speaks CA 4.13 the way libca does: UDP search (VERSION + SEARCH in one
datagram), TCP circuit with VERSION / HOST_NAME / CLIENT_NAME, then
CREATE_CHAN, READ_NOTIFY, WRITE_NOTIFY, EVENT_ADD / EVENT_CANCEL,
CLEAR_CHANNEL and ECHO. Decodes the DBR types as caget -d prints them.

Library use:
    c = CAClient('127.0.0.1', 5064)
    ch = c.connect('LIM:AI')
    v = c.get(ch, DBR_CTRL_DOUBLE)      # dict: value, status, severity, units, ...

Command line (a small caget):
    python3 ca_client.py [-p port] [-d DBR_CTRL_DOUBLE] PV [PV ...]
"""
import math
import os
import socket
import struct
import sys
import time

CA_MINOR = 13
CMD = dict(VERSION=0, EVENT_ADD=1, EVENT_CANCEL=2, WRITE=4, SEARCH=6, ERROR=11,
           CLEAR_CHANNEL=12, RSRV_IS_UP=13, NOT_FOUND=14, READ_NOTIFY=15,
           CREATE_CHAN=18, WRITE_NOTIFY=19, CLIENT_NAME=20, HOST_NAME=21,
           ACCESS_RIGHTS=22, ECHO=23, CREATE_CH_FAIL=26, SERVER_DISCONN=27)
DO_REPLY, DONT_REPLY = 10, 5
DBE_VALUE, DBE_LOG, DBE_ALARM, DBE_PROPERTY = 1, 2, 4, 8

DBR_NAMES = ['STRING', 'SHORT', 'FLOAT', 'ENUM', 'CHAR', 'LONG', 'DOUBLE']
FAMILIES = ['', 'STS_', 'TIME_', 'GR_', 'CTRL_']
DBR = {}
for f, fam in enumerate(FAMILIES):
    for b, base in enumerate(DBR_NAMES):
        DBR['DBR_' + fam + base] = f * 7 + b
DBR['DBR_STSACK_STRING'] = 37
DBR['DBR_CLASS_NAME'] = 38
globals().update(DBR)

OFFSET = [[0, 0, 0, 0, 0, 0, 0], [4, 4, 4, 4, 5, 4, 8], [12, 14, 12, 14, 15, 12, 16],
          [4, 24, 40, 422, 19, 36, 64], [4, 28, 48, 422, 21, 44, 80]]
ELEM = [40, 2, 4, 2, 1, 4, 8]
FMT = ['40s', 'h', 'f', 'H', 'B', 'i', 'd']
CONDITIONS = ['NO_ALARM', 'READ', 'WRITE', 'HIHI', 'HIGH', 'LOLO', 'LOW', 'STATE', 'COS',
              'COMM', 'TIMEOUT', 'HWLIMIT', 'CALC', 'SCAN', 'LINK', 'SOFT', 'BAD_SUB', 'UDF',
              'DISABLE', 'SIMM', 'READ_ACCESS', 'WRITE_ACCESS']
SEVERITIES = ['NO_ALARM', 'MINOR', 'MAJOR', 'INVALID']
ECA_NORMAL = 1


def pad8(n):
    return (n + 7) & ~7


def header(cmd, payload_size, dtype, count, p1, p2):
    if payload_size > 0x3FF0 or count > 0xFFFF:
        return struct.pack('>HHHHIIII', cmd, 0xFFFF, dtype, 0, p1, p2, payload_size, count)
    return struct.pack('>HHHHII', cmd, payload_size, dtype, count, p1, p2)


def cstr(s):
    b = s.encode() + b'\0'
    return b + b'\0' * (pad8(len(b)) - len(b))


def decode_dbr(dtype, count, payload):
    """caget -d style decode of one DBR payload."""
    out = {}
    if dtype == DBR_CLASS_NAME:
        out['value'] = payload[:40].split(b'\0')[0].decode()
        return out
    if dtype == DBR_STSACK_STRING:
        st, sv, ackt, acks = struct.unpack_from('>hhHH', payload, 0)
        out.update(status=st, severity=sv, ackt=ackt, acks=acks,
                   value=[payload[8:48].split(b'\0')[0].decode()])
        return out
    fam, base = divmod(dtype, 7)
    if fam >= 1:
        out['status'], out['severity'] = struct.unpack_from('>hh', payload, 0)
    if fam == 2:
        out['secPastEpoch'], out['nsec'] = struct.unpack_from('>II', payload, 4)
    if fam >= 3 and base != 0:
        if base == 3:
            n, = struct.unpack_from('>h', payload, 4)
            out['strs'] = [payload[6 + 26 * i:6 + 26 * (i + 1)].split(b'\0')[0].decode()
                           for i in range(n)]
        else:
            if base in (2, 6):
                out['precision'], = struct.unpack_from('>h', payload, 4)
                units_at, lim_at = 8, 16
            else:
                units_at, lim_at = 4, 12
            out['units'] = payload[units_at:units_at + 8].split(b'\0')[0].decode()
            names = ['upper_disp', 'lower_disp', 'upper_alarm', 'upper_warning',
                     'lower_warning', 'lower_alarm']
            if fam == 4:
                names += ['upper_ctrl', 'lower_ctrl']
            for i, nm in enumerate(names):
                out[nm], = struct.unpack_from('>' + FMT[base], payload, lim_at + i * ELEM[base])
    off = OFFSET[fam][base]
    vals = []
    for i in range(count):
        v, = struct.unpack_from('>' + FMT[base], payload, off + i * ELEM[base])
        if base == 0:
            v = v.split(b'\0')[0].decode()
        vals.append(v)
    out['value'] = vals
    return out


class CAError(Exception):
    pass


class Channel:
    def __init__(self, name, cid):
        self.name, self.cid, self.sid = name, cid, None
        self.native_type = self.count = self.rights = None


class CAClient:
    def __init__(self, host='127.0.0.1', port=5064, timeout=3.0):
        self.host, self.port, self.timeout = host, port, timeout
        self.tcp = None
        self.buf = b''
        self.next_id = 1
        self.events = []        # (subid, status, decoded) not yet consumed
        self.errors = []        # (cid, eca, original header, message)

    # ---- UDP -------------------------------------------------------------
    def search(self, name, reply=DONT_REPLY, retries=3):
        """UDP name search; returns (address, tcp_port, server_minor) or None.
        With DO_REPLY a NOT_FOUND answer returns 'NOT_FOUND'."""
        sid = self._id()
        name_b = cstr(name)
        msg = header(CMD['VERSION'], 0, 0, CA_MINOR, 0, 0) + \
            header(CMD['SEARCH'], len(name_b), reply, CA_MINOR, sid, sid) + name_b
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.settimeout(self.timeout / retries)
        try:
            for _ in range(retries):
                s.sendto(msg, (self.host, self.port))
                try:
                    data, addr = s.recvfrom(4096)
                except socket.timeout:
                    continue
                pos = 0
                while pos + 16 <= len(data):
                    cmd, size, dtype, count, p1, p2 = struct.unpack_from('>HHHHII', data, pos)
                    body = data[pos + 16:pos + 16 + size]
                    pos += 16 + size
                    if cmd == CMD['SEARCH'] and p2 == sid:
                        minor, = struct.unpack_from('>H', body, 0) if size >= 2 else (0,)
                        ip = addr[0] if p1 == 0xFFFFFFFF else socket.inet_ntoa(struct.pack('>I', p1))
                        return ip, dtype, minor
                    if cmd == CMD['NOT_FOUND'] and p1 == sid:
                        return 'NOT_FOUND'
            return None
        finally:
            s.close()

    # ---- TCP -------------------------------------------------------------
    def _id(self):
        self.next_id += 1
        return self.next_id

    def open(self, port=None, host_name='paras-test', user_name='tester'):
        self.tcp = socket.create_connection((self.host, port or self.port), timeout=self.timeout)
        self.send(header(CMD['VERSION'], 0, 0, CA_MINOR, 0, 0))
        hb, ub = cstr(host_name), cstr(user_name)
        self.send(header(CMD['HOST_NAME'], len(hb), 0, 0, 0, 0) + hb)
        self.send(header(CMD['CLIENT_NAME'], len(ub), 0, 0, 0, 0) + ub)
        cmd, h, _ = self.recv_until(lambda c, h: c == CMD['VERSION'])
        self.server_minor = h[3]
        return self

    def close(self):
        if self.tcp:
            self.tcp.close()
            self.tcp = None

    def send(self, data):
        self.tcp.sendall(data)

    def recv_message(self):
        while True:
            if len(self.buf) >= 16:
                cmd, size, dtype, count, p1, p2 = struct.unpack_from('>HHHHII', self.buf, 0)
                hlen = 16
                if size == 0xFFFF and count == 0:
                    if len(self.buf) < 24:
                        pass
                    else:
                        size, count = struct.unpack_from('>II', self.buf, 16)
                        hlen = 24
                if hlen == 16 or len(self.buf) >= 24:
                    if len(self.buf) >= hlen + size:
                        body = self.buf[hlen:hlen + size]
                        self.buf = self.buf[hlen + size:]
                        return cmd, (cmd, size, dtype, count, p1, p2), body
            chunk = self.tcp.recv(65536)
            if not chunk:
                raise CAError('server closed the circuit')
            self.buf += chunk

    def recv_until(self, match, deadline=None):
        """Read until a message matches. With a deadline (time.time()), give up
        then with socket.timeout even if other traffic keeps arriving."""
        while True:
            if deadline is not None:
                left = deadline - time.time()
                if left <= 0:
                    raise socket.timeout('no matching message before the deadline')
                self.tcp.settimeout(left)
            cmd, h, body = self.recv_message()
            if cmd == CMD['ERROR']:
                orig = struct.unpack_from('>HHHHII', body, 0)
                text = body[16:].split(b'\0')[0].decode()
                self.errors.append((h[4], h[5], orig, text))
            elif cmd == CMD['EVENT_ADD'] and not match(cmd, h):
                self.events.append((h, body))
                continue
            if match(cmd, h):
                return cmd, h, body
            if cmd == CMD['ERROR'] and match(cmd, h):
                return cmd, h, body

    def connect(self, name):
        if self.tcp is None:
            self.open()
        ch = Channel(name, self._id())
        nb = cstr(name)
        self.send(header(CMD['CREATE_CHAN'], len(nb), 0, 0, ch.cid, CA_MINOR) + nb)
        while True:
            cmd, h, _ = self.recv_until(lambda c, h: c in (CMD['ACCESS_RIGHTS'], CMD['CREATE_CHAN'],
                                                           CMD['CREATE_CH_FAIL']) and h[4] == ch.cid)
            if cmd == CMD['CREATE_CH_FAIL']:
                raise CAError('channel %s: CREATE_CH_FAIL' % name)
            if cmd == CMD['ACCESS_RIGHTS']:
                ch.rights = h[5]
                ch.rights_before_create = True
                continue
            ch.native_type, ch.count, ch.sid = h[2], h[3], h[5]
            return ch

    def get_raw(self, ch, dtype=None, count=None):
        dtype = ch.native_type if dtype is None else dtype
        count = ch.count if count is None else count
        ioid = self._id()
        self.send(header(CMD['READ_NOTIFY'], 0, dtype, count, ch.sid, ioid))
        _, h, body = self.recv_until(lambda c, h: c == CMD['READ_NOTIFY'] and h[5] == ioid)
        return h, body

    def get(self, ch, dtype=None, count=None):
        h, body = self.get_raw(ch, dtype, count)
        if h[4] != ECA_NORMAL:
            raise CAError('get %s failed: ECA %d' % (ch.name, h[4]))
        return decode_dbr(h[2], h[3], body)

    def put(self, ch, values, dtype=None, notify=True, full_strings=False):
        dtype = ch.native_type if dtype is None else dtype
        if not isinstance(values, (list, tuple)):
            values = [values]
        if dtype == DBR_STRING and len(values) == 1 and not full_strings:
            body = values[0].encode()[:39] + b'\0'      # as libca/caput sends it
        elif dtype == DBR_STRING:
            body = b''.join(v.encode().ljust(40, b'\0')[:40] for v in values)
        else:
            body = b''.join(struct.pack('>' + FMT[dtype], v) for v in values)
        body += b'\0' * (pad8(len(body)) - len(body))
        if not notify:
            self.send(header(CMD['WRITE'], len(body), dtype, len(values), ch.sid, self._id()) + body)
            return None
        ioid = self._id()
        self.send(header(CMD['WRITE_NOTIFY'], len(body), dtype, len(values), ch.sid, ioid) + body)
        _, h, _ = self.recv_until(lambda c, h: c == CMD['WRITE_NOTIFY'] and h[5] == ioid)
        return h[4]

    def subscribe(self, ch, dtype=None, count=None, mask=DBE_VALUE | DBE_ALARM):
        dtype = ch.native_type if dtype is None else dtype
        count = ch.count if count is None else count
        sub = self._id()
        body = struct.pack('>fffH', 0, 0, 0, mask) + b'\0\0'
        self.send(header(CMD['EVENT_ADD'], 16, dtype, count, ch.sid, sub) + body)
        return sub

    def next_event(self, sub, timeout=None):
        """Next update for `sub`: (eca, decoded) or (eca, None) for the final
        (cancel) reply."""
        for i, (h, body) in enumerate(self.events):
            if h[5] == sub:
                del self.events[i]
                return h[4], (decode_dbr(h[2], h[3], body) if h[1] else None)
        old = self.tcp.gettimeout()
        try:
            _, h, body = self.recv_until(lambda c, h: c == CMD['EVENT_ADD'] and h[5] == sub,
                                         deadline=time.time() + (timeout or self.timeout))
        finally:
            self.tcp.settimeout(old)
        return h[4], (decode_dbr(h[2], h[3], body) if h[1] else None)

    def unsubscribe(self, ch, sub, dtype=None, count=None):
        dtype = ch.native_type if dtype is None else dtype
        count = ch.count if count is None else count
        self.send(header(CMD['EVENT_CANCEL'], 0, dtype, count, ch.sid, sub))

    def clear(self, ch):
        self.send(header(CMD['CLEAR_CHANNEL'], 0, 0, 0, ch.sid, ch.cid))
        self.recv_until(lambda c, h: c == CMD['CLEAR_CHANNEL'] and h[4] == ch.sid)

    def echo(self):
        self.send(header(CMD['ECHO'], 0, 0, 0, 0, 0))
        self.recv_until(lambda c, h: c == CMD['ECHO'])


# ---- caget -d style printing --------------------------------------------
def fmt_num(v):
    if isinstance(v, float):
        if math.isnan(v):
            return 'nan'
        return ('%g' % v) if v != int(v) or abs(v) >= 1e16 else str(int(v))
    return str(v)


def caget_text(name, ch, dtype, d):
    lines = [name,
             '    Native data type: DBF_' + DBR_NAMES[ch.native_type],
             '    Request type:     ' + [k for k, v in DBR.items() if v == dtype][0],
             '    Element count:    %d' % len(d['value']),
             '    Value:            ' + ' '.join(fmt_num(v) for v in d['value'])]
    if 'status' in d:
        lines.append('    Status:           ' + CONDITIONS[d['status']])
        lines.append('    Severity:         ' + SEVERITIES[d['severity']])
    for key, label in [('units', 'Units'), ('precision', 'Precision'),
                       ('lower_disp', 'Lo disp limit'), ('upper_disp', 'Hi disp limit'),
                       ('lower_alarm', 'Lo alarm limit'), ('lower_warning', 'Lo warn limit'),
                       ('upper_warning', 'Hi warn limit'), ('upper_alarm', 'Hi alarm limit'),
                       ('lower_ctrl', 'Lo ctrl limit'), ('upper_ctrl', 'Hi ctrl limit')]:
        if key in d:
            lines.append('    %-18s%s' % (label + ':', fmt_num(d[key])))
    if 'strs' in d:
        lines.append('    Enums:            ' + ', '.join(d['strs']))
    return '\n'.join(lines)


def main(argv):
    port = int(os.environ.get('EPICS_CA_SERVER_PORT', 5064))
    dtype = None
    names = []
    i = 0
    while i < len(argv):
        if argv[i] == '-p':
            port = int(argv[i + 1]); i += 2
        elif argv[i] == '-d':
            dtype = DBR[argv[i + 1]] if argv[i + 1] in DBR else int(argv[i + 1]); i += 2
        else:
            names.append(argv[i]); i += 1
    c = CAClient('127.0.0.1', port)
    for name in names:
        ch = c.connect(name)
        t = ch.native_type if dtype is None else dtype
        print(caget_text(name, ch, t, c.get(ch, t)))
    c.close()


if __name__ == '__main__':
    main(sys.argv[1:])
