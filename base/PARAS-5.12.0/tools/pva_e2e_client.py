# SPDX-License-Identifier: LicenseRef-PARAS
# End-to-end pvAccess check in raw bytes, no EPICS install needed: it speaks
# the protocol itself, so it also tests a client of either byte order.
#
#   python3 tools/pva_e2e_client.py HOST PORT big|little
#
# Needs an IOC with E2E:SP (a double scalar) and E2E:WF (a double array).
# It does the handshake, then GET, PUT, MONITOR, PUT_GET (and the monitor
# update it causes), ARRAY put/get with offset/count/stride, GET_LENGTH and
# GET_FIELD, printing each result. Replies from PARAS must always be
# little-endian whatever the client uses (asserted).
import socket, struct, sys
BIG = sys.argv[3] == 'big'
O = '>' if BIG else '<'
def frame(cmd, payload): return struct.pack(O+'BBBBI', 0xCA, 2, 0x80 if BIG else 0x00, cmd, len(payload)) + payload
def size(n): return bytes([n]) if n < 254 else b'\xfe' + struct.pack(O+'I', n)
def pstr(s): b = s.encode(); return size(len(b)) + b
def pvreq(f='value'): return b'\x80' + pstr('') + size(1) + pstr('field') + b'\x80' + pstr('') + size(1) + pstr(f) + b'\x80' + pstr('') + size(0)

class Conn:
    def __init__(s, h, p): s.s = socket.create_connection((h, p), timeout=5); s.buf = b''
    def frame(s):
        while True:
            while len(s.buf) < 8: s.buf += s.s.recv(65536)
            fl, cmd = s.buf[2], s.buf[3]
            n = struct.unpack_from(('>' if fl & 0x80 else '<') + 'I', s.buf, 4)[0]
            if fl & 1: s.buf = s.buf[8:]; continue
            while len(s.buf) < 8 + n: s.buf += s.s.recv(65536)
            p = s.buf[8:8+n]; s.buf = s.buf[8+n:]
            assert not fl & 0x80, 'server replies must be little-endian'
            return cmd, p
    def expect(s, c):
        while True:
            cmd, p = s.frame()
            if cmd == c: return p
    def send(s, c, p): s.s.sendall(frame(c, p))

# --- reply decoding (replies are little-endian) ---
def rsize(p, i):
    b = p[i]
    if b == 255: return 0, i+1
    if b == 254: return struct.unpack_from('<I', p, i+1)[0], i+5
    return b, i+1
def rstr(p, i): n, i = rsize(p, i); return p[i:i+n].decode(), i+n
def rdesc(p, i):
    c = p[i]; i += 1
    if c in (0x80, 0x81):
        t, i = rstr(p, i); n, i = rsize(p, i); fs = []
        for _ in range(n): nm, i = rstr(p, i); f, i = rdesc(p, i); fs.append((nm, f))
        return ('s', c, fs), i
    if c == 0x88: e, i = rdesc(p, i); return ('sa', e), i
    return ('x', c), i
SC = {0x00:'?',0x20:'b',0x21:'h',0x22:'i',0x23:'q',0x24:'B',0x25:'H',0x26:'I',0x27:'Q',0x42:'f',0x43:'d'}
def rval(p, i, d):
    if d[0] == 's':
        o = {}
        for nm, f in d[2]: o[nm], i = rval(p, i, f)
        return o, i
    if d[0] == 'sa':
        n, i = rsize(p, i); out = []
        for _ in range(n): i += 1; v, i = rval(p, i, d[1]); out.append(v)
        return out, i
    c = d[1]
    if c == 0x60: return rstr(p, i)
    if c & 0x08:
        n, i = rsize(p, i); out = []
        for _ in range(n): v, i = rval(p, i, ('x', c & ~0x08)); out.append(v)
        return out, i
    f = SC[c]; return struct.unpack_from('<'+f, p, i)[0], i + struct.calcsize(f)
def status(p, i):
    if p[i] == 0xFF: return True, i+1
    m, j = rstr(p, i+1); _, j = rstr(p, j); return m, j
def bitset(p, i): n, i = rsize(p, i); return p[i:i+n], i+n

c = Conn(sys.argv[1], int(sys.argv[2]))
c.expect(0x01); c.send(0x01, struct.pack(O+'IHH', 16384, 0x7fff, 0) + pstr('anonymous')); c.expect(0x09)
def chan(name, cid):
    c.send(0x07, struct.pack(O+'HI', 1, cid) + pstr(name)); p = c.expect(0x07)
    return struct.unpack_from('<II', p, 0)[1]
def req(cmd, sid, ioid, sub, body=b''): c.send(cmd, struct.pack(O+'IIB', sid, ioid, sub) + body)
tag = 'BIG   ' if BIG else 'LITTLE'

sp = chan('E2E:SP', 1)
req(0x0A, sp, 0x101, 0x08, pvreq()); p = c.expect(0x0A)
assert struct.unpack_from('<I', p, 0)[0] == 0x101, 'GET INIT request ID'
d, _ = rdesc(p, 6)
def get():
    req(0x0A, sp, 0x101, 0x00); p = c.expect(0x0A); ok, i = status(p, 5); _, i = bitset(p, i); v, _ = rval(p, i, d); return v['value']
print(tag, 'GET', get())
req(0x0B, sp, 0x102, 0x08, pvreq()); c.expect(0x0B)
req(0x0B, sp, 0x102, 0x00, size(1) + bytes([0x02]) + struct.pack(O+'d', 3.5)); p = c.expect(0x0B)
print(tag, 'PUT 3.5 ->', status(p, 5)[0], '; GET', get())
req(0x0D, sp, 0x103, 0x08, pvreq()); c.expect(0x0D); req(0x0D, sp, 0x103, 0x44)
p = c.expect(0x0D); assert struct.unpack_from('<I', p, 0)[0] == 0x103
_, i = bitset(p, 5); v, _ = rval(p, i, d); print(tag, 'MONITOR initial value', v['value'])
req(0x0C, sp, 0x104, 0x08, pvreq()); c.expect(0x0C)
req(0x0C, sp, 0x104, 0x00, size(1) + bytes([0x02]) + struct.pack(O+'d', 9.25)); p = c.expect(0x0C)
ok, i = status(p, 5); _, i = bitset(p, i); v, _ = rval(p, i, d); print(tag, 'PUT_GET 9.25 ->', ok, 'returned', v['value'])
p = c.expect(0x0D); _, i = bitset(p, 5); print(tag, 'MONITOR update after PUT_GET received')
wf = chan('E2E:WF', 2)
req(0x0E, wf, 0x105, 0x08, pvreq()); p = c.expect(0x0E); print(tag, 'ARRAY INIT ->', status(p, 5)[0])
req(0x0E, wf, 0x105, 0x00, size(0) + size(1) + size(4) + b''.join(struct.pack(O+'d', x) for x in (1.5, 2.5, 3.5, 4.5))); p = c.expect(0x0E)
print(tag, 'ARRAY PUT [1.5..4.5] ->', status(p, 5)[0])
req(0x0E, wf, 0x105, 0x40, size(1) + size(2) + size(2)); p = c.expect(0x0E); ok, i = status(p, 5)
n, i = rsize(p, i); print(tag, 'ARRAY GET offset 1 count 2 stride 2 ->', [struct.unpack_from('<d', p, i + 8*k)[0] for k in range(n)])
req(0x0E, wf, 0x105, 0x04); p = c.expect(0x0E); ok, i = status(p, 5); print(tag, 'ARRAY GET_LENGTH ->', rsize(p, i)[0])
c.send(0x11, struct.pack(O+'II', sp, 0x106) + pstr('value')); p = c.expect(0x11); print(tag, 'GET_FIELD value ->', status(p, 4)[0], 'type 0x%02x' % p[5])
