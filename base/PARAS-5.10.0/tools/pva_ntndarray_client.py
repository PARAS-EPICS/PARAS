#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""End-to-end NTNDArray check against a running PARAS IOC.

usage: pva_ntndarray_client.py HOST PORT little|big

Monitors CAM:SIM (simulated camera), writes a 640x480 ushort frame to
CAM:SOFT with PUT, reads it back with GET, and verifies every pixel. Uses its
own pvData decoder (unions, variants, structure arrays, typed arrays).
"""
import socket, struct, sys, hashlib

BIG = sys.argv[3] == 'big'
O = '>' if BIG else '<'

def size(n): return bytes([n]) if n < 254 else b'\xfe' + struct.pack(O + 'I', n)
def pstr(s): b = s.encode(); return size(len(b)) + b
PVREQ = b'\x80' + pstr('') + size(1) + pstr('field') + b'\x80' + pstr('') + size(0)

class Conn:
    def __init__(s, h, p): s.s = socket.create_connection((h, p), timeout=10); s.buf = b''
    def _fill(s, n):
        while len(s.buf) < n:
            chunk = s.s.recv(1 << 20)
            if not chunk: raise EOFError('connection closed')
            s.buf += chunk
    def frame(s):
        while True:
            s._fill(8); fl, cmd = s.buf[2], s.buf[3]
            n = struct.unpack_from(('>' if fl & 0x80 else '<') + 'I', s.buf, 4)[0]
            if fl & 1: s.buf = s.buf[8:]; continue
            s._fill(8 + n); p = s.buf[8:8 + n]; s.buf = s.buf[8 + n:]
            return cmd, p, ('>' if fl & 0x80 else '<')
    def expect(s, c):
        while True:
            cmd, p, e = s.frame()
            if cmd == c: return p, e
    def send(s, c, p):
        s.s.sendall(struct.pack(O + 'BBBBI', 0xCA, 2, 0x80 if BIG else 0, c, len(p)) + p)

# ---- independent pvData decoder ----
SC = {0x00: '?', 0x20: 'b', 0x21: 'h', 0x22: 'i', 0x23: 'q', 0x24: 'B', 0x25: 'H', 0x26: 'I', 0x27: 'Q', 0x42: 'f', 0x43: 'd'}
class R:
    def __init__(s, p, e): s.p, s.i, s.e = p, 0, e
    def u8(s): v = s.p[s.i]; s.i += 1; return v
    def unpack(s, f): v = struct.unpack_from(s.e + f, s.p, s.i); s.i += struct.calcsize(f); return v[0]
    def size(s):
        b = s.u8()
        if b == 255: return -1
        return s.unpack('I') if b == 254 else b
    def str(s): n = s.size(); n = max(n, 0); v = s.p[s.i:s.i + n].decode(); s.i += n; return v
def desc(r):
    c = r.u8()
    if c == 0xFF: return None
    if c in (0x80, 0x81):
        tid = r.str(); n = r.size(); return ('S' if c == 0x80 else 'U', tid, [(r.str(), desc(r)) for _ in range(n)])
    if c == 0x82: return ('V',)
    if c == 0x88: return ('SA', desc(r))
    return ('A', c & ~0x08) if c & 0x08 else ('X', c)
def val(r, d):
    t = d[0]
    if t == 'S': return {n: val(r, f) for n, f in d[2]}
    if t == 'U':
        sel = r.size()
        if sel < 0: return None
        n, f = d[2][sel]; return {n: val(r, f)}
    if t == 'V':
        inner = desc(r); return None if inner is None else val(r, inner)
    if t == 'SA': return [val(r, d[1]) if r.u8() else None for _ in range(r.size())]
    c = d[1]
    if t == 'A':
        n = r.size()
        if c == 0x60: return [r.str() for _ in range(n)]
        f = SC[c]; w = struct.calcsize(f)
        out = struct.unpack_from(r.e + str(n) + f, r.p, r.i); r.i += n * w; return list(out)
    return r.str() if c == 0x60 else r.unpack(SC[c])
def status(r):
    if r.u8() == 0xFF: return True
    m = r.str(); r.str(); return m

c = Conn(sys.argv[1], int(sys.argv[2]))
c.expect(0x01); c.send(0x01, struct.pack(O + 'IHH', 1 << 20, 0x7fff, 0) + pstr('anonymous')); c.expect(0x09)
def chan(name, cid):
    c.send(0x07, struct.pack(O + 'HI', 1, cid) + pstr(name)); p, e = c.expect(0x07)
    return struct.unpack_from(e + 'II', p, 0)[1]
def req(cmd, sid, ioid, sub, body=b''): c.send(cmd, struct.pack(O + 'IIB', sid, ioid, sub) + body)
tag = 'BIG   ' if BIG else 'LITTLE'

# GET INIT gives the type
soft = chan('CAM:SOFT', 1)
req(0x0A, soft, 0x201, 0x08, PVREQ); p, e = c.expect(0x0A)
r = R(p, e); r.i = 5; assert status(r) is True; T = desc(r)
assert T[1] == 'epics:nt/NTNDArray:1.0', T[1]
names = [n for n, _ in T[2]]
print(tag, 'type', T[1], names[:5], '...', len(names), 'fields')

# MONITOR the simulated camera: two frames
sim = chan('CAM:SIM', 2)
req(0x0D, sim, 0x202, 0x08, PVREQ); p, e = c.expect(0x0D); r = R(p, e); r.i = 5; status(r); TS = desc(r)
req(0x0D, sim, 0x202, 0x44)
ids = []
for _ in range(2):
    p, e = c.expect(0x0D); r = R(p, e); r.i = 5; n = r.size(); r.i += n
    v = val(r, TS); ids.append(v['uniqueId'])
    img = v['value']['ubyteValue']; dims = [d['size'] for d in v['dimension']]
print(tag, 'MONITOR CAM:SIM frames uniqueId', ids, 'dims', dims, 'pixels', len(img), 'attribute', v['attribute'][0]['name'], '=', v['attribute'][0]['value'])

# PUT a 640x480 ushort frame: changed {value(1), dimension(7), uniqueId(8)}
W, H = 640, 480
pixels = [(x * 37 + y * 101) & 0xFFFF for y in range(H) for x in range(W)]
body = size(2) + bytes([0x82, 0x01])
body += size(6) + size(W * H) + struct.pack(O + str(W * H) + 'H', *pixels)          # union member 6 = ushortValue
body += size(2) + b''.join(b'\x01' + struct.pack(O + 'iiii?', n, 0, n, 1, False) for n in (W, H))
body += struct.pack(O + 'i', 4242)
req(0x0B, soft, 0x203, 0x08, PVREQ); c.expect(0x0B)
req(0x0B, soft, 0x203, 0x00, body); p, e = c.expect(0x0B); r = R(p, e); r.i = 5
print(tag, 'PUT 640x480 ushort frame (%d byte message) ->' % (len(body) + 13), status(r))

req(0x0A, soft, 0x201, 0x00); p, e = c.expect(0x0A); r = R(p, e); r.i = 5; assert status(r) is True
n = r.size(); r.i += n; v = val(r, T)
back = v['value']['ushortValue']
same = hashlib.sha1(struct.pack('<%dH' % len(back), *back)).hexdigest() == hashlib.sha1(struct.pack('<%dH' % len(pixels), *pixels)).hexdigest()
print(tag, 'GET back: uniqueId', v['uniqueId'], 'dims', [d['size'] for d in v['dimension']], 'uncompressedSize', v['uncompressedSize'], 'pixels identical:', same)

# A frame whose dimensions do not match its data is refused
bad = size(2) + bytes([0x82, 0x00]) + size(6) + size(4) + struct.pack(O + '4H', 1, 2, 3, 4)
bad += size(1) + b'\x01' + struct.pack(O + 'iiii?', 5, 0, 5, 1, False)
req(0x0B, soft, 0x203, 0x00, bad); p, e = c.expect(0x0B); r = R(p, e); r.i = 5
print(tag, 'PUT 4 pixels with dimension 5 ->', status(r))
