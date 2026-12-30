#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
End-to-end test of two-key steering on PARAS:

  paras-device-sim (two Danfysik SYS-9100 supplies, X and Y)
      <- StreamDevice (SYS9100.proto) <- PARAS IOC (sys9100_paras.db x2,
         group PV MAG01:XY) <- paras-keypad-test (MagnetKeyPad logic, one
         PVA put of {x, y} per step)

    python3 Demo/KeypadSteering/keypad_steering_test.py [build/LINUX]

Checks: bumpless start from the supplies' own setpoints, both supplies
written for each two-key step, a single key writes only its supply,
contradictory keys write nothing, the low limit holds, latest-wins on a
slow link (nothing moves after release), interlock trip and reset.
"""
import os
import re
import socket
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))
BUILD = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'build', 'LINUX'))
PX, PY = 4611, 4612          # simulator ports (X, Y)
STEP = 100                   # mA per key step (SetI_con is in mA)

failures = []


def check(name, ok, detail=''):
    print(('PASS  ' if ok else 'FAIL  ') + name + ('' if ok else '   ' + detail))
    if not ok:
        failures.append(name)


class Sim:
    def __init__(self):
        self.log = tempfile.NamedTemporaryFile('w+', suffix='.log', delete=False)
        self.p = subprocess.Popen([os.path.join(BUILD, 'paras-device-sim'), '--quiet',
                                   '--dev', 'sys9100:%d' % PX, '--dev', 'sys9100:%d' % PY],
                                  stdin=subprocess.PIPE, stdout=self.log, stderr=subprocess.STDOUT, text=True)
        time.sleep(0.3)

    def ctl(self, line):
        self.p.stdin.write(line + '\n')
        self.p.stdin.flush()
        time.sleep(0.05)

    def raw(self, port, text):
        s = socket.create_connection(('127.0.0.1', port))
        s.sendall(text.encode())
        s.close()

    def lines(self):
        self.log.flush()
        with open(self.log.name) as f:
            return f.read().splitlines()

    def writes(self, since):
        """(time, port, value) of every 'DA 0 n' after line index `since`."""
        out = []
        for l in self.lines()[since:]:
            m = re.match(r'\s*([\d.]+) (\d+) sys9100 <- DA 0 (\d+)$', l)
            if m:
                out.append((float(m.group(1)), int(m.group(2)), int(m.group(3))))
        return out

    def stop(self):
        try:
            self.ctl('quit')
        except Exception:
            pass
        self.p.wait(timeout=5)


class Ioc:
    def __init__(self, db):
        env = dict(os.environ, STREAM_PROTOCOL_PATH=HERE,
                   PARAS_STREAM_PORT_PSX='127.0.0.1:%d' % PX, PARAS_STREAM_PORT_PSY='127.0.0.1:%d' % PY)
        self.log = tempfile.NamedTemporaryFile('w+', suffix='.log', delete=False)
        self.p = subprocess.Popen([os.path.join(BUILD, 'CAPVAServerDemo'), db, os.path.join(BUILD, 'parasSupport.dbd')],
                                  env=env, stdin=subprocess.PIPE, stdout=self.log, stderr=subprocess.STDOUT, text=True)
        time.sleep(4)

    def stop(self):
        try:
            self.p.stdin.write('exit\n')
            self.p.stdin.flush()
            self.p.wait(timeout=5)
        except Exception:
            self.p.kill()


def tool(*args):
    r = subprocess.run([os.path.join(BUILD, args[0])] + list(args[1:]), capture_output=True, text=True, timeout=20)
    return r.stdout + r.stderr


def caget(pv):
    out = tool('paras-caget', pv).split()
    return out[-1] if out else ''


def keys(script, *extra):
    out = tool('paras-keypad-test', '--step', str(STEP), *extra, script)
    m = re.search(r'end\s+MAG01:XY \{x: (-?\d+), y: (-?\d+)\}\s+puts (\d+)\s+failures (\d+)', out)
    if not m:
        print(out)
        return None
    return dict(x=int(m.group(1)), y=int(m.group(2)), puts=int(m.group(3)), failures=int(m.group(4)), text=out)


def main():
    db = tempfile.NamedTemporaryFile('w', suffix='.db', delete=False)
    db.write(subprocess.run(['bash', os.path.join(HERE, 'make_xy_db.sh')], capture_output=True, text=True).stdout)
    db.close()

    sim = Sim()
    # Supplies already running before the IOC starts: X 20 A, Y 5 A.
    sim.raw(PX, 'N\r\nDA 0 20000\r\n')
    sim.raw(PY, 'N\r\nDA 0 5000\r\n')
    time.sleep(0.2)
    ioc = Ioc(db.name)
    sim.ctl('log on')
    try:
        check('IOC loads the two supplies and the group',
              'Failed' not in open(ioc.log.name).read() and 'x' in tool('paras-pvinfo', 'MAG01:XY'))

        # 1. Bumpless: the steering group starts from the supplies' setpoints.
        r = keys('0:+x 1:-x', '--coalesce', '5000')      # no step: just read the start
        check('bumpless start: group = supplies (20000, 5000)', r and (r['x'], r['y']) == (20000, 5000), str(r))

        # 2. UpX + UpY held 1 s: every step is one put that writes both supplies.
        n = len(sim.lines())
        r = keys('0:+x 15:+/ 1000:-x 1000:-/')
        time.sleep(0.3)
        w = sim.writes(n)
        xs = [v for t, p, v in w if p == PX]
        ys = [v for t, p, v in w if p == PY]
        check('UpX+UpY: 5 steps, both axes +500', r and r['puts'] == 5 and (r['x'], r['y']) == (20500, 5500), str(r))
        check('UpX+UpY: each step reaches both supplies', xs == [20100, 20200, 20300, 20400, 20500] and
              ys == [5100, 5200, 5300, 5400, 5500], '%s %s' % (xs, ys))
        pairs = [(a, b) for a, b in zip([t for t, p, v in w if p == PX], [t for t, p, v in w if p == PY])]
        check('UpX+UpY: X and Y written within 20 ms of each other',
              pairs and max(abs(a - b) for a, b in pairs) <= 0.020, str(pairs))

        # 3. DownX + UpY.
        r = keys('0:+z 20:+/ 450:-z 450:-/')
        check('DownX+UpY: x -300, y +300', r and (r['x'], r['y']) == (20200, 5800), str(r))

        # 4. One key: only its supply is written.
        n = len(sim.lines())
        r = keys('0:+x 250:-x')
        time.sleep(0.3)
        w = sim.writes(n)
        check('UpX alone: x +200, y unchanged', r and (r['x'], r['y']) == (20400, 5800), str(r))
        check('UpX alone: the Y supply is not written', [p for t, p, v in w] == [PX, PX], str(w))

        # 5. Contradictory keys: nothing is sent.
        n = len(sim.lines())
        r = keys('0:+x 10:+z 450:-x 450:-z')
        time.sleep(0.3)
        check('UpX+DownX cancel: no put, no write', r and r['puts'] == 0 and not sim.writes(n), str(r))

        # 6. Low limit: DownY from 5800 in 2000 mA steps stops at 0.
        n = len(sim.lines())
        r = keys('0:+. 1000:-.', '--step', '2000')
        time.sleep(0.3)
        w = sim.writes(n)
        check('DownY clamps at 0 (no negative setpoint)', r and r['y'] == 0 and min(v for t, p, v in w) >= 0,
              str(r) + ' ' + str(w))
        keys('0:+/ 100:-/', '--step', '5800')           # back to 5800 (one step)

        # 7. Slow link: latest wins, nothing moves after the keys are up.
        sim.ctl('%d delay 450' % PX)
        time.sleep(1.5)
        n = len(sim.lines())
        r = keys('0:+x 10:+. 1500:-x 1500:-.')
        released = time.time()
        time.sleep(1.5)
        sim.ctl('%d delay 0' % PX)
        w = sim.writes(n)
        check('slow link: fewer puts than steps (latest wins)', r and 0 < r['puts'] < 8, str(r and r['puts']))
        check('slow link: supplies end at the group value',
              r and [v for t, p, v in w if p == PX][-1] == r['x'] and [v for t, p, v in w if p == PY][-1] == r['y'],
              str(w[-4:]))
        check('slow link: no backlog (last write = last target)', 'latest wins' in (r or {}).get('text', ''))

        # 8. Interlock trip on X and reset.
        tool('paras-caput', 'MAG01:X:ON_CMD', '1')
        time.sleep(1.5)
        check('X on, no interlock', caget('MAG01:X:ON_OFF') == 'On' and caget('MAG01:X:ALL_NLK') == 'Okay')
        sim.ctl('%d interlock door on' % PX)
        time.sleep(1.5)
        check('door interlock: X trips off',
              caget('MAG01:X:ON_OFF') == 'Off' and caget('MAG01:X:ALL_NLK') == 'Interlock' and
              caget('MAG01:X:FLT_DOOR_SW') == 'Interlock' and caget('MAG01:X:RDY_STS') == 'NotReady')
        check('door interlock on X: Y stays on', caget('MAG01:Y:ON_OFF') == 'On')
        sim.ctl('%d interlock door off' % PX)
        tool('paras-caput', 'MAG01:X:RST_CMD', '1')       # reset, then FLNK ON_CMD
        time.sleep(1.5)
        check('reset: X back on, interlock clear', caget('MAG01:X:ON_OFF') == 'On' and caget('MAG01:X:ALL_NLK') == 'Okay')
    finally:
        ioc.stop()
        sim.stop()
    print('keypad_steering_test: %s (%d failed)' % ('PASS' if not failures else 'FAIL', len(failures)))
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
