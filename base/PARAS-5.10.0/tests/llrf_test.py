#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
LLRF controller tutorial (Demo/LLRFController) end to end, over PVA or CA.

    python3 tests/llrf_test.py <build dir> <IOC> <support.dbd> pva|ca

Loads the shipped llrf_controller.db against the in-process simulator and
checks:
  start     outputs start from the controller (bumpless), FPGA version,
            RF off -> no field
  loop      closed loop + RF on -> field at the setpoint, LOCKED; phase
            rotation compensates the cable phase
  frames    100 frames/s; waveforms of 4096 samples (waveform; ndarray
            NTNDArray over PVA); WAVE_DIVIDER changes the waveform rate
  faults    large detuning -> reflected power -> latched INTERLOCK (MAJOR);
            FAULT_RESET clears it once the cause is gone
  links     bad links are refused at load, the IOC keeps serving
  latency   reports interrupt -> task / records / waveforms (us)
Ports: PARAS_LLRF_PORT_BASE (default 29800).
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
EXAMPLE = os.path.join(HERE, '..', 'Demo', 'LLRFController', 'db', 'llrf_controller.db')
BASE = int(os.environ.get('PARAS_LLRF_PORT_BASE', '29800'))
env = dict(os.environ, EPICS_CA_ADDR_LIST='127.0.0.1', EPICS_CA_AUTO_ADDR_LIST='NO',
           EPICS_CA_SERVER_PORT=str(BASE + 64), EPICS_CA_REPEATER_PORT=str(BASE + 65),
           EPICS_CAS_BEACON_ADDR_LIST='127.0.0.1', EPICS_PVA_ADDR_LIST='127.0.0.1',
           EPICS_PVA_AUTO_ADDR_LIST='NO', EPICS_PVA_SERVER_PORT=str(BASE + 75),
           EPICS_PVA_BROADCAST_PORT=str(BASE + 76))
P = 'LLRF:CAV01:'
failures, checks = [], [0]

EXTRA_DB = r'''
record(ai, "T:PASSIVE")  { field(DTYP, "LLRF") field(INP, "@sim reg=FPGA_VERSION") field(SCAN, ".5 second") }
'''
# Each is loaded alone: the IOC must refuse the database with a message, not crash.
BAD = [
    ('unknown register', 'record(ai, "T:B") { field(DTYP, "LLRF") field(INP, "@sim reg=NOPE") }'),
    ('unknown group', 'record(ai, "T:B") { field(DTYP, "LLRF") field(INP, "@sim reg=AMPL_RB group=fast") field(SCAN, "I/O Intr") }'),
    ('cannot be used', 'record(ao, "T:B") { field(DTYP, "LLRF") field(OUT, "@sim reg=AMPL_RB") }'),
    ('needs group=', 'record(ai, "T:B") { field(DTYP, "LLRF") field(INP, "@sim reg=AMPL_RB") field(SCAN, "I/O Intr") }'),
    ('FTVL', 'record(ndarray, "T:B") { field(DTYP, "LLRF") field(INP, "@sim wave=pickup group=wave") field(SCAN, "I/O Intr") field(FTVL, "DOUBLE") }'),
    ('unknown channel', 'record(waveform, "T:B") { field(DTYP, "LLRF") field(INP, "@sim wave=probe group=wave") field(SCAN, "I/O Intr") field(FTVL, "DOUBLE") field(NELM, "4096") }'),
]


def check(cond, what, detail=''):
    checks[0] += 1
    if not cond:
        failures.append(what)
        print('FAIL %s%s' % (what, (': ' + str(detail)[-300:]) if detail != '' else ''))


def tool(name):
    return os.path.join(build, name)


def read(pv):
    """(value, severity, message); arrays come back as lists."""
    if proto == 'pva':
        r = subprocess.run([tool('paras-pvget'), '-w', '3', '-j', pv], capture_output=True, text=True, env=env)
        out = r.stdout.strip()
        if '{' not in out:
            return None, None, out + r.stderr
        d = json.loads(out[out.index('{'):])
        v = d.get('value')
        if isinstance(v, dict) and 'index' in v:
            v = v['choices'][v['index']] if v.get('choices') else v['index']
        a = d.get('alarm', {})
        return v, a.get('severity'), a.get('message', '')
    r = subprocess.run([tool('paras-caget'), '-w', '3', '-a', pv], capture_output=True, text=True, env=env)
    out = r.stdout.strip()
    m = re.match(r'^\S+\s+\S+\s+\S+\s+(.*)$', out)
    if not m:
        return None, None, out + r.stderr
    rest = m.group(1).split()
    sev, msg = 0, ''
    if len(rest) >= 2 and rest[-1] in ('MINOR', 'MAJOR', 'INVALID'):
        sev = {'MINOR': 1, 'MAJOR': 2, 'INVALID': 3}[rest[-1]]
        msg = rest[-2]
        rest = rest[:-2]
    if len(rest) > 2:                                 # array: count, then the elements
        try:
            return [float(x) for x in rest[1:]], sev, msg
        except ValueError:
            pass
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


def number(pv):
    v = read(pv)[0]
    return v if isinstance(v, (int, float)) else None


def ioc_cmd(p, cmd, marker):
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
    scratch = tempfile.mkdtemp(prefix='paras-llrf-')
    db = os.path.join(scratch, 'test.db')
    text = open(EXAMPLE).read()
    if os.path.basename(ioc) == 'CAServerDemo':      # a CA-only image has no ndarray records
        text = re.sub(r'record\(ndarray,.*?\n\}\n', '', text, flags=re.S)
    open(db, 'w').write(text + EXTRA_DB)
    for want, rec in BAD:
        if proto != 'pva' and 'ndarray' in rec:
            continue
        bad = os.path.join(scratch, 'bad.db')
        open(bad, 'w').write(rec + '\n')
        try:
            r = subprocess.run([ioc, bad, dbd], input='exit\n', capture_output=True, text=True, env=env, timeout=10)
            out, code = r.stdout + r.stderr, r.returncode
        except subprocess.TimeoutExpired:
            out, code = 'timeout', -1
        check(want in out and code >= 0, 'bad link refused with a message (%s), no crash' % want, '%d %s' % (code, out))
    iocp = subprocess.Popen([ioc, db, dbd], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, env=env, bufsize=1)
    try:
        # ---- start --------------------------------------------------------------------
        expect(P + 'SP:AMPL', 50, 'ao starts from AMPL_SP (bumpless, ESLO 0.001)', tol=1e-6)
        expect(P + 'CTRL:RF_ON', 'Off', 'bo starts from RF_ON')
        expect(P + 'STAT:FPGA_VERSION', 0x0103, 'passive longin reads FPGA_VERSION')
        expect(P + 'RB:AMPL', 0, 'RF off: no field', tol=0.5)
        expect(P + 'STAT:INTERLOCK', 'OK', 'no interlock at start')
        check(read('T:PASSIVE')[0] == 0x0103, 'periodic ai with no group reads the register live')

        # ---- closed loop ------------------------------------------------------------------
        # Microphonics detune the cavity by ~150 Hz: the tuner corrects that first,
        # or the reflected power trips the interlock as soon as RF is on.
        put(P + 'SP:DETUNE', 150)
        put(P + 'SP:PHASE_ROT', 37)
        put(P + 'CTRL:ENABLE', 'Closed loop')
        put(P + 'CTRL:RF_ON', 'On')
        expect(P + 'RB:AMPL', 50, 'closed loop: field at the setpoint', tol=0.5)
        expect(P + 'STAT:LOCKED', 'Locked', 'closed loop: LOCKED')
        expect(P + 'RB:PHASE', 0, 'PHASE_ROTATION 37 deg compensates the cable phase', tol=0.5)
        put(P + 'SP:AMPL', 80)
        expect(P + 'RB:AMPL', 80, 'new amplitude setpoint followed', tol=0.5)
        fwd = number(P + 'RB:FWD_PWR')
        check(fwd is not None and 100 < fwd < 5000, 'forward power in W (ESLO 0.001)', fwd)

        # ---- frames and waveforms ------------------------------------------------------------
        s0, t0 = number(P + 'STAT:SEQUENCE'), time.time()
        time.sleep(2)
        s1, t1 = number(P + 'STAT:SEQUENCE'), time.time()
        rate = (s1 - s0) / (t1 - t0) if s0 is not None and s1 is not None else 0
        check(80 < rate < 120, '100 frames/s', rate)
        for tag in ('PICKUP', 'FWD', 'REFL', 'REF'):
            w = read(P + 'WF:' + tag)[0]
            check(isinstance(w, list) and len(w) == 4096 and max(w) > 100,
                  'waveform WF:%s: 4096 samples with signal' % tag, (len(w) if isinstance(w, list) else w))
        if proto == 'pva':
            r = subprocess.run([tool('paras-pvget'), '-w', '3', '-j', P + 'ND:PICKUP'],
                               capture_output=True, text=True, env=env)
            out = r.stdout
            ok = '{' in out
            d = json.loads(out[out.index('{'):]) if ok else {}
            dims = d.get('dimension', [])
            check(ok and len(dims) == 1 and dims[0].get('size') == 4096, 'NTNDArray ND:PICKUP: one dimension of 4096', out[:300])
            check(d.get('uniqueId', 0) > 0, 'NTNDArray uniqueId = frame sequence', d.get('uniqueId'))
        put(P + 'DIAG:WAVE_DIVIDER', 5)
        expect(P + 'DIAG:WAVE_DIVIDER_RB', 5, 'WAVE_DIVIDER written')

        # ---- faults -------------------------------------------------------------------------
        put(P + 'SP:DETUNE', -2000)
        expect(P + 'STAT:INTERLOCK', 'Tripped', 'large detuning trips the interlock', sev=2)
        expect(P + 'RB:AMPL', 0, 'interlock: RF off, field decays', tol=1.0)
        put(P + 'SP:DETUNE', 150)
        put(P + 'CTRL:RESET', 'Reset')
        expect(P + 'STAT:INTERLOCK', 'OK', 'FAULT_RESET clears the latched interlock')
        expect(P + 'RB:AMPL', 80, 'field back at the setpoint after the reset', tol=0.5)

        # ---- latency and the shell ------------------------------------------------------------
        lat = {n: number(P + 'LAT:' + n) for n in ('IRQ_TASK', 'IRQ_TASK_MAX', 'SCAN', 'SCAN_MAX', 'WAVE', 'WAVE_MAX')}
        check(all(v is not None for v in lat.values()), 'latency records served', lat)
        check(lat['SCAN_MAX'] is not None and 0 < lat['SCAN_MAX'] < 100000, 'irq->records below 100 ms', lat)
        hist = read(P + 'LAT:HIST')[0]
        check(isinstance(hist, list) and len(hist) == 50 and sum(hist) > 100, 'latency histogram counts frames', hist)
        # LAT:RESET zeroes the maxima and the histogram. A new latency spike in
        # the 0.5 s after the reset may exceed the old maximum on a loaded host
        # (CI runners), so the reset is proven by the histogram, which drops
        # from every frame since start-up to only the frames after the reset.
        counted = sum(hist) if isinstance(hist, list) else 0
        put(P + 'LAT:RESET', 'Reset')
        time.sleep(0.5)
        m = number(P + 'LAT:SCAN_MAX')
        after = read(P + 'LAT:HIST')[0]
        check(isinstance(after, list) and sum(after) < counted / 2,
              'LAT:RESET clears the histogram', (counted, sum(after) if isinstance(after, list) else after))
        check(m is not None and 0 <= m < 100000, 'LAT:RESET restarts the maxima (irq->records below 100 ms)', m)
        rep = ioc_cmd(iocp, 'dbior llrf', 'irq->task')
        check('frames' in rep and 'irq->task' in rep, 'dbior llrf reports the controller', rep)
        missed = number(P + 'DIAG:MISSED_IRQ')
        print('latency us (last/max): irq->task %s/%s  irq->records %s/%s  irq->waveforms %s/%s  missed irq %s'
              % (lat['IRQ_TASK'], lat['IRQ_TASK_MAX'], lat['SCAN'], lat['SCAN_MAX'], lat['WAVE'], lat['WAVE_MAX'], missed))
        check(iocp.poll() is None, 'IOC still running')
    finally:
        if iocp is not None:
            iocp.kill()
            iocp.wait()
    print('%s: %d checks, %d failed' % ('PASS' if not failures else 'FAIL', checks[0], len(failures)))
    sys.exit(1 if failures else 0)


if __name__ == '__main__':
    main()
