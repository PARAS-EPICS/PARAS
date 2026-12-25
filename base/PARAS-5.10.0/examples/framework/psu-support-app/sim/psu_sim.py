#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
Power-supply simulator for psuSupport: one TCP port per supply.

    python3 psu_sim.py 9101 [9102 ...]

Protocol (one line per command, "\n"): *IDN?, CURR <A>, CURR?, MEAS:CURR?,
MEAS:VOLT?, OUTP 0|1, OUTP?. The current ramps to the setpoint at 20 A/s
while the output is on (0 A when off); the load is 0.25 ohm. Setpoints
outside 0..100 A answer "ERR range".
"""
import socket, sys, threading, time

RAMP = 20.0
LOAD = 0.25


class Supply:
    def __init__(self, port):
        self.port, self.setpoint, self.current, self.output = port, 0.0, 0.0, 0
        self.t = time.monotonic()
        self.lock = threading.Lock()

    def step(self):
        now = time.monotonic()
        dt, self.t = now - self.t, now
        target = self.setpoint if self.output else 0.0
        d = target - self.current
        self.current += max(-RAMP * dt, min(RAMP * dt, d))

    def handle(self, line):
        with self.lock:
            self.step()
            cmd = line.strip()
            if cmd == '*IDN?':
                return 'PARAS-SIM,PSU-100,SN%d,1.0' % self.port
            if cmd == 'CURR?':
                return '%.6f' % self.setpoint
            if cmd == 'MEAS:CURR?':
                return '%.6f' % self.current
            if cmd == 'MEAS:VOLT?':
                return '%.6f' % (self.current * LOAD)
            if cmd == 'OUTP?':
                return str(self.output)
            if cmd.startswith('CURR '):
                try:
                    v = float(cmd[5:])
                except ValueError:
                    return 'ERR syntax'
                if not 0 <= v <= 100:
                    return 'ERR range'
                self.setpoint = v
                return 'OK'
            if cmd in ('OUTP 0', 'OUTP 1'):
                self.output = int(cmd[-1])
                return 'OK'
            return 'ERR unknown command'


def serve(sock, supply):
    while True:
        conn, _ = sock.accept()
        threading.Thread(target=client, args=(conn, supply), daemon=True).start()


def client(conn, supply):
    buf = b''
    with conn:
        while True:
            data = conn.recv(256)
            if not data:
                return
            buf += data
            while b'\n' in buf:
                line, buf = buf.split(b'\n', 1)
                conn.sendall((supply.handle(line.decode(errors='replace')) + '\n').encode())


def main():
    ports = [int(p) for p in sys.argv[1:]] or [9101]
    for p in ports:
        s = socket.socket()
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind(('0.0.0.0', p))
        s.listen(4)
        threading.Thread(target=serve, args=(s, Supply(p)), daemon=True).start()
        print('PSU simulator on port %d' % p, flush=True)
    try:
        while True:
            time.sleep(1)
    except KeyboardInterrupt:
        pass


if __name__ == '__main__':
    main()
