#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
"stream" device support (StreamDevice .proto files) against
paras-danfysik-sim, end to end.

    python3 tests/stream_test.py <build dir> <IOC> <support.dbd> pva|ca

Loads Demo/StreamExample/db/danfysik.db (the shipped example) plus records of
the other supported types from a test protocol file, and checks over PVA
(paras-pvget -j) or CA (paras-caget -a):

  example   readbacks scaled by ESLO, status bits, version string, the
            setpoint starting from the supply's value (@init, bumpless),
            power on -> current ramps to the setpoint, polarity
  types     longin, longout, mbbi, mbbo, stringin, stringout
  I/O Intr  a record on an unsolicited message processes for each one
  faults    supply muted -> INVALID/TIMEOUT; garbage -> INVALID/CALC;
            interlock bit -> PS1:INTERLOCK; connections dropped -> the port
            reconnects and the records recover without a restart; an
            unreachable port -> INVALID/COMM; slow replies within ReplyTimeout
  shell     dbior "stream" reports the port
Ports: PARAS_STREAM_PORT_BASE (default 29700).
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import time

build, ioc, dbd, proto = sys.argv[1:5]
HERE = os.path.dirname(os.path.abspath(__file__))
EXAMPLE = os.path.join(HERE, '..', 'Demo', 'StreamExample')
BASE = int(os.environ.get('PARAS_STREAM_PORT_BASE', '29700'))
SIM_PORT = BASE + 20
SIM2_PORT = BASE + 22          # a second supply, for the asynchronous checks
DEAD_PORT = BASE + 21          # nothing listens here
env = dict(os.environ, EPICS_CA_ADDR_LIST='127.0.0.1', EPICS_CA_AUTO_ADDR_LIST='NO',
           EPICS_CA_SERVER_PORT=str(BASE + 64), EPICS_CA_REPEATER_PORT=str(BASE + 65),
           EPICS_CAS_BEACON_ADDR_LIST='127.0.0.1', EPICS_PVA_ADDR_LIST='127.0.0.1',
           EPICS_PVA_AUTO_ADDR_LIST='NO', EPICS_PVA_SERVER_PORT=str(BASE + 75),
           EPICS_PVA_BROADCAST_PORT=str(BASE + 76),
           PARAS_STREAM_PORT_PS1='127.0.0.1:%d' % SIM_PORT,
           PARAS_STREAM_PORT_PS2='127.0.0.1:%d' % SIM2_PORT,
           PARAS_STREAM_PORT_DEAD='127.0.0.1:%d' % DEAD_PORT)
failures, checks = [], [0]

TEST_PROTO = r'''
Terminator   = CR;
InTerminator = LF CR;
ReplyTimeout = 1000;
ReadTimeout  = 100;
rawCurrent   { out "AD 8"; in "%d"; }
rawSetpoint  { out "WA %06d"; }
polarity     { out "PO"; in "%{+|-}"; }
polaritySet  { out "PO %{+|-}"; @init { out "PO"; in "%{+|-}"; } }
command      { out "%s"; }
mode         { out "CMD"; in "%s"; }
event        { in "EVT %d"; }
'''

DB = r'''
record(longin, "T:RAW")      { field(DTYP, "stream") field(INP, "@test.proto rawCurrent PS1") field(SCAN, ".5 second") }
record(longout, "T:RAWSP")   { field(DTYP, "stream") field(OUT, "@test.proto rawSetpoint PS1") }
record(mbbi, "T:POL")        { field(DTYP, "stream") field(INP, "@test.proto polarity PS1") field(SCAN, ".5 second")
                               field(ZRST, "Plus") field(ONST, "Minus") }
record(mbbo, "T:POLSET")     { field(DTYP, "stream") field(OUT, "@test.proto polaritySet PS1")
                               field(ZRST, "Plus") field(ONST, "Minus") }
record(stringout, "T:CMD")   { field(DTYP, "stream") field(OUT, "@test.proto command PS1") }
record(stringin, "T:MODE")   { field(DTYP, "stream") field(INP, "@test.proto mode PS1") field(SCAN, ".5 second") }
record(longin, "T:EVT")      { field(DTYP, "stream") field(INP, "@test.proto event PS1") field(SCAN, "I/O Intr") }
record(ai, "T:DEAD")         { field(DTYP, "stream") field(INP, "@test.proto rawCurrent DEAD") field(SCAN, "1 second") }
# Asynchronous processing: an output that is also scanned (puts must still
# work), a record posting on every processing, and a soft counter that must
# keep running while a device is silent.
record(longout, "T:SCANSP")  { field(DTYP, "stream") field(OUT, "@test.proto rawSetpoint PS2") field(SCAN, "1 second") }
record(longin, "T:EVERY")    { field(DTYP, "stream") field(INP, "@test.proto rawCurrent PS2") field(SCAN, "1 second") field(MDEL, "-1") }
record(calc, "T:TICK")       { field(SCAN, ".1 second") field(CALC, "A+1") field(INPA, "T:TICK NPP") }
'''


def check(cond, what, detail=''):
    checks[0] += 1
    if not cond:
        failures.append(what)
        print('FAIL %s%s' % (what, (': ' + str(detail)[-300:]) if detail != '' else ''))


def tool(name):
    return os.path.join(build, name)


def read(pv):
    """(value, severity, message) of a PV, or (None, None, text)."""
    if proto == 'pva':
        r = subprocess.run([tool('paras-pvget'), '-w', '3', '-j', pv], capture_output=True, text=True, env=env)
        out = r.stdout.strip()
        if '{' not in out:
            return None, None, out + r.stderr
        d = json.loads(out[out.index('{'):])
        v = d.get('value')
        if isinstance(v, dict):                       # enum
            v = v.get('choices', [None] * 16)[v.get('index', 0)] if v.get('choices') else v.get('index')
        a = d.get('alarm', {})
        return v, a.get('severity'), a.get('message', '')
    r = subprocess.run([tool('paras-caget'), '-w', '3', '-a', pv], capture_output=True, text=True, env=env)
    out = r.stdout.strip()
    m = re.match(r'^\S+\s+(?:<undefined>|\S+\s+\S+)\s+(.*)$', out)
    if not m:
        return None, None, out + r.stderr
    rest = m.group(1).split()
    sev, msg = 0, ''
    if len(rest) >= 2 and rest[-1] in ('MINOR', 'MAJOR', 'INVALID'):
        sev = {'MINOR': 1, 'MAJOR': 2, 'INVALID': 3}[rest[-1]]
        msg = rest[-2]
        rest = rest[:-2]
    v = ' '.join(rest)
    try:
        v = float(v)
    except ValueError:
        pass
    return v, sev, msg


def put(pv, value):
    t = 'paras-pvput' if proto == 'pva' else 'paras-caput'
    return subprocess.run([tool(t), '-w', '3', pv, str(value)], capture_output=True, text=True, env=env)


def wait_for(pv, pred, seconds=8.0):
    end = time.time() + seconds
    last = None
    while time.time() < end:
        last = read(pv)
        if last[1] is not None and pred(*last):
            return True, last
        time.sleep(0.1)
    return False, last


def expect(pv, value, what, sev=0, tol=1e-6, seconds=8.0):
    def ok(v, s, m):
        if s != sev:
            return False
        if isinstance(value, (int, float)) and isinstance(v, (int, float)):
            return abs(v - value) <= tol
        return v == value
    good, last = wait_for(pv, ok, seconds)
    check(good, what, '%s got %s' % (pv, last))


def alarm(pv, cond, what, seconds=8.0):
    ok, last = wait_for(pv, lambda v, s, m: s == 3 and (proto == 'ca' or m.startswith(cond)), seconds)
    check(ok and (proto == 'pva' or last[2] == cond), what, last)


def sim_cmd(s, cmd):
    s.stdin.write(cmd + '\n')
    s.stdin.flush()
    return s.stdout.readline().strip()


def ioc_cmd(p, cmd, marker):
    """Run a shell command in the IOC; return output up to a line containing marker."""
    p.stdin.write(cmd + '\n')
    p.stdin.flush()
    lines, end = [], time.time() + 5
    while time.time() < end:
        line = p.stdout.readline()
        if not line:
            break
        lines.append(line)
        if marker in line:
            break
    return ''.join(lines)


def main():
    scratch = tempfile.mkdtemp(prefix='paras-stream-')
    open(os.path.join(scratch, 'test.proto'), 'w').write(TEST_PROTO)
    db = os.path.join(scratch, 'test.db')
    open(db, 'w').write(open(os.path.join(EXAMPLE, 'db', 'danfysik.db')).read() + DB)
    env['STREAM_PROTOCOL_PATH'] = '%s:%s' % (os.path.abspath(EXAMPLE), scratch)
    sim2 = subprocess.Popen([tool('paras-danfysik-sim'), '--port', str(SIM2_PORT), '--quiet'],
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, bufsize=1)
    sim = subprocess.Popen([tool('paras-danfysik-sim'), '--port', str(SIM_PORT), '--slew', '400000'],
                           stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           text=True, bufsize=1)
    line = sim.stdout.readline()
    check('simulator on' in line, 'paras-danfysik-sim starts', line)
    # Start state of the supply: setpoint 12.5 A, power off.
    iocp = None
    try:
        sock_ok = sim_cmd(sim, 'get')
        check(sock_ok.startswith('current'), 'simulator answers get', sock_ok)
        iocp = subprocess.Popen([ioc, db, dbd], stdin=subprocess.PIPE,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env, bufsize=1)

        # ---- the example -----------------------------------------------------------------
        expect('PS1:POWER:RBV', 'Off', 'bi from status character 0 (main power off)')
        expect('PS1:CURRENT', 0, 'ai readback, power off: 0 A')
        expect('PS1:INTERLOCK', 'OK', 'bi from status bit 3 ($1 argument)')
        expect('PS1:RAMPING', 'Stable', 'bi from status bit 22')
        ok, last = wait_for('PS1:STATUS', lambda v, s, m: s == 0 and isinstance(v, str) and len(v) == 24)
        check(ok and last[0].startswith('!'), 'stringin %24c: the status string', last)
        expect('PS1:VERSION', 'PARAS-SIM DANFYSIK 8000 1.0', 'stringin %[^\\r] (passive, processed at start)')
        expect('PS1:CURRENT:SP', 0, 'ao @init reads the setpoint (bumpless start)')
        expect('PS1:POWER', 'Off', 'bo @init reads the power state')
        expect('PS1:POLARITY', 'Positive', 'bo @init reads the polarity')

        put('PS1:CURRENT:SP', 50)
        expect('PS1:CURRENT:SP:RBV', 50, 'ao writes "WA %06d" (500000 ppm), readback 50 A', tol=1e-3)
        put('PS1:POWER', 'On')
        expect('PS1:POWER:RBV', 'On', 'bo writes N: power on')
        expect('PS1:CURRENT', 50, 'current ramps to the setpoint', tol=1e-3)
        expect('PS1:VOLTAGE', 22.5, 'voltage follows the current (ESLO 0.00005)', tol=1e-3)
        expect('PS1:RAMPING', 'Stable', 'ramp finished')
        put('PS1:POLARITY', 'Negative')
        expect('T:POL', 'Minus', 'bo polarity written; mbbi %{+|-} reads it back')

        # ---- other record types ------------------------------------------------------------
        expect('T:RAW', 500000, 'longin %d: raw ppm')
        put('T:RAWSP', 250000)
        ok = False
        for _ in range(40):
            if 'setpoint 250000' in sim_cmd(sim, 'get'):
                ok = True
                break
            time.sleep(0.1)
        check(ok, 'longout "WA %06d" reaches the supply')
        expect('T:POLSET', 'Plus', 'mbbo @init read the polarity at start')
        put('T:POLSET', 'Minus')
        expect('T:POL', 'Minus', 'mbbo writes %{+|-} (Minus)')
        put('T:POLSET', 'Plus')
        expect('T:POL', 'Plus', 'mbbo writes %{+|-} (Plus)')
        expect('T:MODE', 'REM', 'stringin %s')
        put('T:CMD', 'LOC')
        expect('T:MODE', 'LOC', 'stringout %s sends a command (LOC)')
        put('T:CMD', 'REM')
        expect('T:MODE', 'REM', 'stringout back to remote')

        # ---- I/O Intr ----------------------------------------------------------------------
        sim_cmd(sim, 'unsolicited EVT 17')
        expect('T:EVT', 17, 'I/O Intr record processes on an unsolicited message')
        sim_cmd(sim, 'unsolicited EVT 42')
        expect('T:EVT', 42, 'I/O Intr: the next message')
        sim_cmd(sim, 'unsolicited NOISE')
        time.sleep(0.5)
        check(read('T:EVT')[0] == 42, 'I/O Intr: a message that does not match is ignored', read('T:EVT'))

        # ---- asynchronous processing -------------------------------------------------------
        # A put to an output that is also scanned: accepted, and the device has it.
        r = put('T:SCANSP', 333000)
        check(r.returncode == 0, 'put to a scanned stream output accepted', r.stdout + r.stderr)
        ok = False
        for _ in range(40):
            if 'setpoint 333000' in sim_cmd(sim2, 'get'):
                ok = True
                break
            time.sleep(0.1)
        check(ok, 'put to a scanned stream output reaches the device')
        expect('T:SCANSP', 333000, 'the scanned output keeps the value put')

        # One monitor update per scan, each with the device's value.
        mon = 'paras-pvmonitor' if proto == 'pva' else 'paras-camonitor'
        r = subprocess.run(['timeout', '3.5', tool(mon), 'T:EVERY'], capture_output=True, text=True, env=env)
        updates = [l for l in r.stdout.splitlines() if 'T:EVERY' in l]
        check(3 <= len(updates) <= 5, 'one update per scan (3.5 s at 1 s: 3-5 with the first)', r.stdout)

        # ---- faults ------------------------------------------------------------------------
        sim_cmd(sim, 'interlock 5 on')   # water flow: sets bit 3 (any interlock) and trips
        expect('PS1:INTERLOCK', 'Interlock', 'interlock bit set -> PS1:INTERLOCK (OSV MAJOR)', sev=2)
        expect('PS1:POWER:RBV', 'Off', 'interlock trips the power')
        sim_cmd(sim, 'interlock 5 off')
        put('PS1:RESET', 'Reset')
        expect('PS1:INTERLOCK', 'OK', 'interlock cleared')

        sim_cmd(sim, 'delay 300')
        expect('PS1:CURRENT:SP:RBV', 25, 'slow replies (300 ms) within ReplyTimeout', tol=1e-3)
        sim_cmd(sim, 'delay 0')

        sim_cmd(sim, 'mute on')
        # The silent supply's records wait on its port's worker, not on the
        # IOC's scan task: a soft record keeps processing at 10 Hz.
        time.sleep(1.5)
        t0 = read('T:TICK')[0]
        time.sleep(2.0)
        t1 = read('T:TICK')[0]
        check(isinstance(t0, (int, float)) and isinstance(t1, (int, float)) and t1 - t0 >= 15,
              'device silent: other records keep scanning (counter +%s in 2 s)' % (
                  (t1 - t0) if isinstance(t0, (int, float)) and isinstance(t1, (int, float)) else '?'))
        # Muted, each polled record waits ReplyTimeout in turn on the shared port.
        alarm('PS1:CURRENT', 'TIMEOUT', 'supply muted -> INVALID/TIMEOUT', seconds=25)
        sim_cmd(sim, 'mute off')
        expect('PS1:CURRENT', 0, 'answers again -> NO_ALARM without a restart', tol=1e-3, seconds=25)

        sim_cmd(sim, 'garbage on')
        alarm('PS1:CURRENT', 'CALC', 'reply does not match the protocol -> INVALID/CALC')
        sim_cmd(sim, 'garbage off')
        expect('PS1:CURRENT', 0, 'matching replies again -> NO_ALARM', tol=1e-3)
        # A record that went TIMEOUT then CALC (same severity) must clear too.
        expect('PS1:CURRENT:SP:RBV', 25, 'TIMEOUT then CALC on one record: cleared when replies match', tol=1e-3,
               seconds=15)

        sim_cmd(sim, 'drop')
        time.sleep(0.3)
        expect('PS1:CURRENT:SP:RBV', 25, 'connection dropped -> reconnects, records recover', tol=1e-3, seconds=12)
        sim_cmd(sim, 'unsolicited EVT 99')
        expect('T:EVT', 99, 'I/O Intr works after the reconnect')

        alarm('T:DEAD', 'COMM', 'unreachable port -> INVALID/COMM')
        if proto == 'pva':
            m = read('T:DEAD')[2]
            check(m.count('not connected') <= 1 and m.count('cannot connect to 127.0.0.1:%d' % DEAD_PORT) == 1,
                  'COMM message names the cause once', m)

        # ---- shell ---------------------------------------------------------------------------
        out = ioc_cmd(iocp, 'dbior stream', 'DEAD')
        check(re.search(r'PS1 \(127\.0\.0\.1:%d\)\s+connected' % SIM_PORT, out) is not None,
              'dbior "stream" reports the connected port', out)
        check(re.search(r'DEAD \(127\.0\.0\.1:%d\)\s+NOT connected' % DEAD_PORT, out) is not None, 'dbior reports the unreachable port', out)
    finally:
        # The IOC is asked to exit, so that a coverage build writes its counts
        # (gcov writes them at a normal exit, not when the process is killed).
        if iocp and iocp.poll() is None:
            try:
                iocp.stdin.write('exit\n')
                iocp.stdin.flush()
                iocp.wait(timeout=10)
            except Exception:
                pass
        for p in (sim, sim2):
            if p and p.poll() is None:
                try:
                    p.terminate()           # the simulator exits normally on SIGTERM
                    p.wait(timeout=5)
                except Exception:
                    pass
        for p in (iocp, sim, sim2):
            if p and p.poll() is None:
                try:
                    p.kill()
                    p.wait(timeout=5)
                except Exception:
                    pass
    print('stream_test (%s): %s (%d checks%s)' % (proto, 'PASS' if not failures else 'FAIL', checks[0],
                                                 ', %d failed' % len(failures) if failures else ''))
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
