#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
A minimal pvAccess server that forces crossing ECHO probes, for the archiver
test: on the client's first liveness probe it sends its own probe and takes
the client's as the answer (the probes crossed), then mirrors every ECHO it is
not waiting for, as the PARAS server does. A client that answers its own
answer bouncing back starts an endless ECHO ping-pong (PARAS 2.16.2 sent over
a million ECHOs in seconds). Answers search requests and the handshake only.

    python3 tests/pva_echo_crossing_server.py <udp port> <tcp port> <seconds>

Prints the number of ECHO messages the client sent.
"""
import socket, struct, sys, threading, time

UDP, TCP, SECONDS = int(sys.argv[1]), int(sys.argv[2]), float(sys.argv[3])
counts = {'client_echoes': 0}

def pstr(s):
    b = s.encode()
    return bytes([len(b)]) + b

def frame(cmd, payload=b'', flags=0x40):
    return struct.pack('<BBBBI', 0xCA, 2, flags, cmd, len(payload)) + payload

def udp_loop():
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    u.bind(('127.0.0.1', UDP))
    while True:
        data, (host, port) = u.recvfrom(65536)
        if len(data) < 8 or data[3] != 0x03:
            continue
        p = data[8:]
        e = '>' if data[2] & 0x80 else '<'              # the sender's byte order
        seq = struct.unpack_from(e + 'i', p, 0)[0]
        rport = struct.unpack_from(e + 'H', p, 24)[0]
        i = 26
        nproto = p[i]; i += 1
        for _ in range(nproto):
            i += 1 + p[i]
        nch = struct.unpack_from(e + 'H', p, i)[0]; i += 2
        ids = []
        for _ in range(nch):
            ids.append(struct.unpack_from(e + 'i', p, i)[0]); i += 4
            i += 1 + p[i]
        resp = b'G' * 12 + struct.pack('>i', seq) + bytes(10) + b'\xff\xff' + bytes(4) + struct.pack('>H', TCP)
        resp += pstr('tcp') + b'\x01' + struct.pack('>H', len(ids)) + b''.join(struct.pack('>i', x) for x in ids)
        u.sendto(struct.pack('>BBBBI', 0xCA, 2, 0xC0, 0x04, len(resp)) + resp, (host, rport or port))

def recv_all(c, n):
    b = b''
    while len(b) < n:
        k = c.recv(n - len(b))
        if not k:
            raise EOFError
        b += k
    return b

def tcp_conn(c):
    try:
        serve(c)
    except (EOFError, OSError):
        pass

def serve(c):
    c.sendall(frame(0x02, b'', 0x41))                                   # set byte order
    c.sendall(frame(0x01, struct.pack('<IH', 16384, 0x7FFF) + b'\x01' + pstr('anonymous')))
    crossed, pending = False, False
    while True:
        h = recv_all(c, 8)
        n = struct.unpack_from('<I', h, 4)[0]
        body = recv_all(c, n) if n else b''
        cmd = h[3]
        if cmd == 0x01:
            c.sendall(frame(0x09, b'\xff'))                              # validated
        elif cmd == 0x02:
            counts['client_echoes'] += 1
            if not crossed:                                              # the crossing
                crossed = True
                c.sendall(frame(0x02, b''))                              # our probe ...
                pending = True                                           # ... and the client's
                pending = False                                          #     taken as its answer
            elif pending:
                pending = False
            else:
                c.sendall(frame(0x02, body))                             # mirror, as PARAS does

threading.Thread(target=udp_loop, daemon=True).start()
srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(('127.0.0.1', TCP)); srv.listen(4)
def accept():
    while True:
        c, _ = srv.accept()
        threading.Thread(target=tcp_conn, args=(c,), daemon=True).start()
threading.Thread(target=accept, daemon=True).start()
time.sleep(SECONDS)
print('client ECHO messages in %.0f s: %d' % (SECONDS, counts['client_echoes']))
