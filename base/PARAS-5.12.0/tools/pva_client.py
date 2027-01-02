# SPDX-License-Identifier: LicenseRef-PARAS
"""
Minimal pvAccess client for testing PARAS (no EPICS install needed).

Wire helpers and message formats follow tools/pva_e2e_client.py, which is
tested against the PARAS PVA server. Supports what the cross-protocol tests
need: connect, get (whole record or one field), put of a double, and a
monitor on `value`.

    c = PVAClient('127.0.0.1', 5075)
    sid = c.channel('LIM:AO')
    c.get(sid)['display']['units']
    c.put_double(sid, 3.5)
    m = c.monitor(sid); c.next_update(m)   # -> value
"""
import socket
import struct
import time

O = '<'


def frame(cmd, payload):
    return struct.pack(O + 'BBBBI', 0xCA, 2, 0x00, cmd, len(payload)) + payload


def size(n):
    return bytes([n]) if n < 254 else b'\xfe' + struct.pack(O + 'I', n)


def pstr(s):
    b = s.encode()
    return size(len(b)) + b


def pvreq(field=None):
    """pvRequest for the whole record (field=None) or one top-level field."""
    if field is None:
        return b'\x80' + pstr('') + size(1) + pstr('field') + b'\x80' + pstr('') + size(0)
    return (b'\x80' + pstr('') + size(1) + pstr('field') + b'\x80' + pstr('') + size(1) +
            pstr(field) + b'\x80' + pstr('') + size(0))


def rsize(p, i):
    b = p[i]
    if b == 255:
        return 0, i + 1
    if b == 254:
        return struct.unpack_from('<I', p, i + 1)[0], i + 5
    return b, i + 1


def rstr(p, i):
    n, i = rsize(p, i)
    return p[i:i + n].decode(), i + n


def rdesc(p, i):
    c = p[i]
    i += 1
    if c in (0x80, 0x81):
        _, i = rstr(p, i)
        n, i = rsize(p, i)
        fs = []
        for _ in range(n):
            nm, i = rstr(p, i)
            f, i = rdesc(p, i)
            fs.append((nm, f))
        return ('s', c, fs), i
    if c == 0x88:
        e, i = rdesc(p, i)
        return ('sa', e), i
    return ('x', c), i


SC = {0x00: '?', 0x20: 'b', 0x21: 'h', 0x22: 'i', 0x23: 'q', 0x24: 'B', 0x25: 'H', 0x26: 'I',
      0x27: 'Q', 0x42: 'f', 0x43: 'd'}


def rval(p, i, d):
    if d[0] == 's':
        o = {}
        for nm, f in d[2]:
            o[nm], i = rval(p, i, f)
        return o, i
    c = d[1]
    if c == 0x60:
        return rstr(p, i)
    if c == 0x68:
        n, i = rsize(p, i)
        out = []
        for _ in range(n):
            v, i = rstr(p, i)
            out.append(v)
        return out, i
    if c & 0x08:
        n, i = rsize(p, i)
        out = []
        for _ in range(n):
            v, i = rval(p, i, ('x', c & ~0x08))
            out.append(v)
        return out, i
    f = SC[c]
    return struct.unpack_from('<' + f, p, i)[0], i + struct.calcsize(f)


def field_count(d):
    """Bits a field takes in a pvAccess changed-bitset (itself + subfields)."""
    if d[0] == 's':
        return 1 + sum(field_count(f) for _, f in d[2])
    return 1


def bit_set(bits, k):
    return k // 8 < len(bits) and (bits[k // 8] >> (k % 8)) & 1


def field_offset(d, parts, offset=0):
    """Bit position of the field at `parts` in structure `d`."""
    if not parts:
        return offset
    if d[0] != 's':
        return None
    k = offset + 1
    for nm, f in d[2]:
        if nm == parts[0]:
            return field_offset(f, parts[1:], k)
        k += field_count(f)
    return None


def rpartial(p, i, d, bits, offset=0):
    """Decode only the fields marked in `bits` (a monitor update): a set bit
    means that field, with all its subfields, is serialized."""
    if bit_set(bits, offset):
        return rval(p, i, d)
    if d[0] != 's':
        return None, i
    out = {}
    k = offset + 1
    for nm, f in d[2]:
        n = field_count(f)
        if any(bit_set(bits, b) for b in range(k, k + n)):
            out[nm], i = rpartial(p, i, f, bits, k)
        k += n
    return out, i


def status(p, i):
    if p[i] == 0xFF:
        return True, i + 1
    m, j = rstr(p, i + 1)
    _, j = rstr(p, j)
    return m, j


def bitset(p, i):
    n, i = rsize(p, i)
    return p[i:i + n], i + n


class PVAClient:
    def __init__(self, host='127.0.0.1', port=5075, timeout=3.0, user=None, client_host=None):
        """user given: authenticate with method "ca" (user and host, as
        pvxs and pvAccessCPP clients do), else "anonymous"."""
        self.s = socket.create_connection((host, port), timeout=timeout)
        self.buf = b''
        self.pending = []           # frames read while waiting for another
        self.next_id = 0x100
        self.expect(0x01)
        head = struct.pack(O + 'IHH', 16384, 0x7fff, 0)
        if user is None:
            self.send(0x01, head + pstr('anonymous'))
        else:
            # {string user, string host} with its type: 0x80 structure, id,
            # member count, then each name and type (0x60 string).
            auth = (bytes([0x80]) + pstr('') + size(2) + pstr('user') + bytes([0x60]) +
                    pstr('host') + bytes([0x60]) + pstr(user) + pstr(client_host or ''))
            self.send(0x01, head + pstr('ca') + auth)
        self.expect(0x09)

    def close(self):
        self.s.close()

    def send(self, cmd, payload):
        self.s.sendall(frame(cmd, payload))

    def _frame(self):
        while True:
            while len(self.buf) < 8:
                chunk = self.s.recv(65536)
                if not chunk:
                    raise ConnectionError('PVA server closed the connection')
                self.buf += chunk
            fl, cmd = self.buf[2], self.buf[3]
            n = struct.unpack_from(('>' if fl & 0x80 else '<') + 'I', self.buf, 4)[0]
            if fl & 1:                       # control message
                self.buf = self.buf[8:]
                continue
            while len(self.buf) < 8 + n:
                chunk = self.s.recv(65536)
                if not chunk:
                    raise ConnectionError('PVA server closed the connection')
                self.buf += chunk
            p = self.buf[8:8 + n]
            self.buf = self.buf[8 + n:]
            return cmd, p

    def expect(self, cmd, ioid=None, deadline=None):
        for k, (c, p) in enumerate(self.pending):
            if c == cmd and (ioid is None or struct.unpack_from('<I', p, 0)[0] == ioid):
                del self.pending[k]
                return p
        while True:
            if deadline is not None:
                left = deadline - time.time()
                if left <= 0:
                    raise socket.timeout('no matching message before the deadline')
                self.s.settimeout(left)
            c, p = self._frame()
            if c == cmd and (ioid is None or struct.unpack_from('<I', p, 0)[0] == ioid):
                return p
            self.pending.append((c, p))

    def _id(self):
        self.next_id += 1
        return self.next_id

    def channel(self, name):
        cid = self._id()
        self.send(0x07, struct.pack(O + 'HI', 1, cid) + pstr(name))
        p = self.expect(0x07)
        return struct.unpack_from('<II', p, 0)[1]

    def req(self, cmd, sid, ioid, sub, body=b''):
        self.send(cmd, struct.pack(O + 'IIB', sid, ioid, sub) + body)

    def get(self, sid, field=None):
        ioid = self._id()
        self.req(0x0A, sid, ioid, 0x08, pvreq(field))
        p = self.expect(0x0A, ioid)
        ok, i = status(p, 5)
        d, _ = rdesc(p, i)
        self.req(0x0A, sid, ioid, 0x00)
        p = self.expect(0x0A, ioid)
        ok, i = status(p, 5)
        _, i = bitset(p, i)
        v, _ = rval(p, i, d)
        return v

    def put_double(self, sid, value):
        ioid = self._id()
        self.req(0x0B, sid, ioid, 0x08, pvreq('value'))
        self.expect(0x0B, ioid)
        self.req(0x0B, sid, ioid, 0x00, size(1) + bytes([0x02]) + struct.pack(O + 'd', value))
        ok, _ = status(self.expect(0x0B, ioid), 5)
        return ok

    def put_path(self, sid, path, value, code='d'):
        """Put one field, given by its path ('control.SP.setpoint'), of any
        structure; `code` is the struct format of its type ('d' double,
        'i' int32). The field's bit is its position in the structure."""
        ioid = self._id()
        self.req(0x0B, sid, ioid, 0x08, pvreq())
        p = self.expect(0x0B, ioid)
        ok, i = status(p, 5)
        d, _ = rdesc(p, i)
        offset = field_offset(d, path.split('.'))
        if offset is None:
            raise KeyError(path)
        nbytes = offset // 8 + 1
        bits = bytearray(nbytes)
        bits[offset // 8] |= 1 << (offset % 8)
        self.req(0x0B, sid, ioid, 0x00, size(nbytes) + bytes(bits) + struct.pack(O + code, value))
        ok, _ = status(self.expect(0x0B, ioid), 5)
        return ok

    def monitor(self, sid):
        """Start a monitor on `value`; returns its handle for next_update()."""
        ioid = self._id()
        self.req(0x0D, sid, ioid, 0x08, pvreq('value'))
        p = self.expect(0x0D, ioid)
        ok, i = status(p, 5)
        d, _ = rdesc(p, i)
        self.req(0x0D, sid, ioid, 0x44)
        return (ioid, d)

    def next_update(self, handle, timeout=3.0):
        """`value` from the next monitor update (None if the update did not
        change `value`, e.g. alarm or time stamp only)."""
        ioid, d = handle
        old = self.s.gettimeout()
        try:
            p = self.expect(0x0D, ioid, deadline=time.time() + timeout)
        finally:
            self.s.settimeout(old)
        changed, i = bitset(p, 5)
        v, _ = rpartial(p, i, d, changed)
        return (v or {}).get('value')
