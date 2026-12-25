#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
"Modbus TCP" device support against paras-modbus-server, end to end.

    python3 tests/modbus_test.py <build dir> <IOC> <support.dbd> pva|ca

Starts paras-modbus-server with known register contents, an IOC with one
record of every supported type and data type, and checks over PVA (value
and alarm from paras-pvget -j) or CA (paras-caget -a):

  inputs    UINT16, INT16 with LINR, FLOAT32 CDAB, INT32, FLOAT64, BCD16, a
            discrete input, a register bit, mbbi states, mbbiDirect; a ramp
            on I/O Intr updates; a Modbus exception -> INVALID/READ
  outputs   initial readback (bumpless start), ao FLOAT32, longout, bo on a
            coil and on a register bit (read-modify-write), mbbo state value,
            mbboDirect; a value that does not fit -> HWLIMIT, nothing written
  failures  server muted -> INVALID/COMM on every record; unmuted -> back to
            NO_ALARM without a restart; server killed and restarted ->
            reconnect; an unreachable device -> INVALID/COMM; a write while
            disconnected is refused, not queued
  shell     dbior "Modbus TCP" reports the connections
Ports: PARAS_MODBUS_PORT_BASE (default 29500).
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import time

build, ioc, dbd, proto = sys.argv[1:5]
BASE = int(os.environ.get('PARAS_MODBUS_PORT_BASE', '29500'))
MB_PORT = BASE + 20
DEAD_PORT = BASE + 21          # nothing listens here
env = dict(os.environ, EPICS_CA_ADDR_LIST='127.0.0.1', EPICS_CA_AUTO_ADDR_LIST='NO',
           EPICS_CA_SERVER_PORT=str(BASE + 64), EPICS_CA_REPEATER_PORT=str(BASE + 65),
           EPICS_CAS_BEACON_ADDR_LIST='127.0.0.1', EPICS_PVA_ADDR_LIST='127.0.0.1',
           EPICS_PVA_AUTO_ADDR_LIST='NO', EPICS_PVA_SERVER_PORT=str(BASE + 75),
           EPICS_PVA_BROADCAST_PORT=str(BASE + 76))
failures, checks = [], [0]


def check(cond, what, detail=''):
    checks[0] += 1
    if not cond:
        failures.append(what)
        print('FAIL %s%s' % (what, (': ' + str(detail)[-300:]) if detail != '' else ''))


H = '@127.0.0.1:%d' % MB_PORT
DB = r'''
record(longin, "MB:U16")    { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=HR addr=0") field(SCAN, "I/O Intr") }
record(ai, "MB:I16")        { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=HR addr=1 type=INT16") field(SCAN, "I/O Intr")
                              field(LINR, "LINEAR") field(ESLO, "0.1") field(PREC, "2") }
record(ai, "MB:F32")        { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=IR addr=0 type=FLOAT32 order=CDAB") field(SCAN, "I/O Intr")
                              field(HIGH, "100") field(HSV, "MINOR") }
record(longin, "MB:I32")    { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=IR addr=4 type=INT32") field(SCAN, "I/O Intr") }
record(ai, "MB:F64")        { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=IR addr=6 type=FLOAT64 order=DCBA") field(SCAN, "1 second") }
record(longin, "MB:BCD")    { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=IR addr=12 type=BCD16") field(SCAN, ".5 second") }
record(bi, "MB:DI")         { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=DI addr=2") field(SCAN, "I/O Intr")
                              field(ZNAM, "Off") field(ONAM, "On") }
record(bi, "MB:BIT")        { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=HR addr=5 bit=3") field(SCAN, "I/O Intr")
                              field(ZNAM, "Clear") field(ONAM, "Set") }
record(mbbi, "MB:MODE")     { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=HR addr=6") field(SCAN, "I/O Intr")
                              field(ZRVL, "0") field(ZRST, "Off") field(ONVL, "5") field(ONST, "Standby") field(TWVL, "9") field(TWST, "Run") }
record(mbbiDirect, "MB:FLAGS") { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=HR addr=7") field(SCAN, "I/O Intr") }
record(longin, "MB:RAMP")   { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=IR addr=10 poll=50") field(SCAN, "I/O Intr") }
record(ai, "MB:NOREG")      { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=HR addr=9999 type=FLOAT32") field(SCAN, "I/O Intr") }
record(ao, "MB:SP")         { field(DTYP, "Modbus TCP") field(OUT, "%(H)s table=HR addr=20 type=FLOAT32") field(PREC, "3") }
record(longout, "MB:LO")    { field(DTYP, "Modbus TCP") field(OUT, "%(H)s table=HR addr=30") }
record(bo, "MB:COIL")       { field(DTYP, "Modbus TCP") field(OUT, "%(H)s table=COIL addr=7") field(ZNAM, "Off") field(ONAM, "On") }
record(bo, "MB:BOBIT")      { field(DTYP, "Modbus TCP") field(OUT, "%(H)s table=HR addr=40 bit=2") field(ZNAM, "Off") field(ONAM, "On") }
record(mbbo, "MB:CMD")      { field(DTYP, "Modbus TCP") field(OUT, "%(H)s table=HR addr=41")
                              field(ZRVL, "0") field(ZRST, "Stop") field(ONVL, "5") field(ONST, "Start") field(TWVL, "7") field(TWST, "Reset") }
record(mbboDirect, "MB:OUTBITS") { field(DTYP, "Modbus TCP") field(OUT, "%(H)s table=HR addr=42") }
record(ao, "MB:INITSP")     { field(DTYP, "Modbus TCP") field(OUT, "%(H)s table=HR addr=50 type=INT16") field(LINR, "LINEAR") field(ESLO, "0.5") }
record(stringin, "MB:DEADSTAT") { field(INP, "MB:DEAD.STAT") field(SCAN, "1 second") }
record(longin, "MB:DEADSTATN") { field(INP, "MB:DEAD.STAT") field(SCAN, "1 second") }
record(longin, "MB:U32BIG") { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=IR addr=14 type=UINT32") field(SCAN, "I/O Intr") }
record(longin, "MB:U16TWIN") { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=HR addr=0") field(SCAN, "I/O Intr") }
record(longin, "MB:U16SLOW") { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=HR addr=0 poll=500") field(SCAN, "I/O Intr") }
record(bi, "MB:REGBI")      { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=HR addr=6") field(SCAN, "I/O Intr")
                              field(ZNAM, "Zero") field(ONAM, "NonZero") }
record(longout, "MB:LO0")   { field(DTYP, "Modbus TCP") field(OUT, "%(H)s table=HR addr=0") }
record(bi, "MB:COILBI")    { field(DTYP, "Modbus TCP") field(INP, "%(H)s table=COIL addr=7") field(SCAN, "I/O Intr")
                              field(ZNAM, "Off") field(ONAM, "On") }
record(longout, "MB:LOBAD") { field(DTYP, "Modbus TCP") field(OUT, "%(H)s table=HR addr=20000") }
record(ai, "MB:DEAD")       { field(DTYP, "Modbus TCP") field(INP, "@127.0.0.1:%(D)d table=HR addr=0 timeout=300") field(SCAN, "1 second") }
''' % {'H': H, 'D': DEAD_PORT}

SETS = ['HR:0=1234', 'HR:1=-25:INT16', 'IR:0=3.25:FLOAT32:CDAB', 'IR:4=-100000:INT32',
        'IR:6=-2.5e7:FLOAT64:DCBA', 'IR:12=4321:BCD16', 'DI:2=1', 'HR:5=8', 'HR:6=9', 'HR:7=10',
        'HR:20=7.5:FLOAT32', 'HR:40=257', 'HR:50=-8:INT16', 'HR:41=5',
        'IR:14=3000000000:UINT32']


def start_server():
    s = subprocess.Popen([os.path.join(build, 'paras-modbus-server'), '--port', str(MB_PORT), '--quiet',
                          '--ramp', 'IR:10:100'] + sum([['--set', x] for x in SETS], []),
                         stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1)
    line = s.stdout.readline()
    check('listening' in line, 'paras-modbus-server starts', line)
    return s


def server_cmd(s, cmd):
    s.stdin.write(cmd + '\n')
    s.stdin.flush()
    return s.stdout.readline().strip()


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
    # NAME DATE TIME VALUE [STATUS SEVERITY]   or   NAME <undefined> VALUE [...]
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


def wait_for(pv, pred, seconds=6.0):
    end = time.time() + seconds
    last = None
    while time.time() < end:
        last = read(pv)
        if pred(*last):
            return True, last
        time.sleep(0.1)
    return False, last


def expect(pv, value, what, sev=0, tol=1e-6):
    def ok(v, s, m):
        if s != sev:
            return False
        if isinstance(value, (int, float)) and isinstance(v, (int, float)):
            return abs(v - value) <= tol
        return v == value
    good, last = wait_for(pv, ok)
    check(good, what, '%s got %s' % (pv, last))


def main():
    scratch = tempfile.mkdtemp(prefix='paras-modbus-')
    db = os.path.join(scratch, 'modbus.db')
    open(db, 'w').write(DB)
    server = start_server()
    iocp = subprocess.Popen([ioc, db, dbd], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, env=env)
    try:
        # ---- inputs ------------------------------------------------------------------
        expect('MB:U16', 1234, 'UINT16 holding register -> longin')
        expect('MB:I16', -2.5, 'INT16 with LINR LINEAR ESLO 0.1 -> ai')
        expect('MB:F32', 3.25, 'FLOAT32 word-swapped (CDAB) input register -> ai')
        expect('MB:I32', -100000, 'INT32 over two input registers -> longin')
        expect('MB:F64', -2.5e7, 'FLOAT64 little-endian (DCBA) -> ai, periodic scan')
        expect('MB:BCD', 4321, 'BCD16 -> longin')
        expect('MB:DI', 'On', 'discrete input -> bi')
        expect('MB:BIT', 'Set', 'register bit 3 -> bi')
        expect('MB:MODE', 'Run', 'mbbi state from its state value (TWVL 9)')
        expect('MB:FLAGS', 10, 'mbbiDirect')
        ok, last = wait_for('MB:NOREG', lambda v, s, m: s == 3 and m.startswith('READ'))
        check(ok and (proto == 'ca' or 'illegal data address' in last[2]),
              'exception 2 (illegal data address) -> INVALID/READ with the exception in the message', last)
        ok, last = wait_for('MB:DEAD', lambda v, s, m: s == 3)
        check(ok and last[2].startswith('COMM'), 'unreachable device -> INVALID/COMM', last)
        expect('MB:DEADSTAT', 'COMM', 'link to .STAT of a device alarm reads the condition (COMM)')
        expect('MB:DEADSTATN', 9, 'link to .STAT as a number: COMM = 9')

        # I/O Intr on change: the ramp increments every 100 ms.
        v1 = read('MB:RAMP')[0]
        time.sleep(1.0)
        v2 = read('MB:RAMP')[0]
        check(isinstance(v1, (int, float)) and isinstance(v2, (int, float)) and v2 - v1 >= 5,
              'I/O Intr record follows the device (ramp, 50 ms poll)', (v1, v2))

        # Value alarms still work on Modbus inputs.
        server_cmd(server, 'set IR 0 150 FLOAT32 CDAB')
        expect('MB:F32', 150, 'value alarm HIGH/MINOR on a Modbus input', sev=1)
        server_cmd(server, 'set IR 0 3.25 FLOAT32 CDAB')

        # ---- outputs ------------------------------------------------------------------
        expect('MB:SP', 7.5, 'ao initial readback from the device (bumpless start)', tol=1e-4)
        expect('MB:INITSP', -4.0, 'ao INT16 readback converted with ESLO (-8 * 0.5)')
        expect('MB:CMD', 'Start', 'mbbo readback picks the state of the device value (ONVL 5)')
        put('MB:SP', 12.25)
        check(server_cmd(server, 'get HR 20 FLOAT32') == 'HR 20 = 12.25', 'ao FLOAT32 write (FC 16)')
        put('MB:LO', 4242)
        check(server_cmd(server, 'get HR 30') == 'HR 30 = 4242', 'longout write (FC 6)')
        put('MB:COIL', 'On')
        check(server_cmd(server, 'get COIL 7') == 'COIL 7 = 1', 'bo on a coil (FC 5)')
        put('MB:BOBIT', 'On')
        check(server_cmd(server, 'get HR 40') == 'HR 40 = 261', 'bo on register bit 2: read-modify-write keeps the other bits')
        put('MB:CMD', 'Reset')
        check(server_cmd(server, 'get HR 41') == 'HR 41 = 7', 'mbbo writes the state value (TWVL 7)')
        put('MB:OUTBITS', 6)
        check(server_cmd(server, 'get HR 42') == 'HR 42 = 6', 'mbboDirect write')
        put('MB:LO', 70000)
        time.sleep(0.3)
        _, sev, msg = read('MB:LO')
        check(sev == 3 and server_cmd(server, 'get HR 30') == 'HR 30 = 4242',
              'longout 70000 does not fit UINT16: alarm, nothing written', (sev, msg))
        put('MB:LO', 17)
        expect('MB:LO', 17, 'next good write clears the alarm')

        # More inputs and outputs: a UINT32 beyond a longin, a coil read as a number,
        # a shared poll block and another poll period, a register as bi, a write into a
        # polled block, a write to a missing register, a coil switched off.
        ok, last = wait_for('MB:U32BIG', lambda v, s, m: s == 2)
        check(ok and (proto == 'ca' or last[2].startswith('HWLIMIT')),
              'UINT32 3e9 does not fit a longin: clamped, MAJOR/HWLIMIT', last)
        expect('MB:U16TWIN', 1234, 'two records on the same register share a poll block')
        expect('MB:U16SLOW', 1234, 'the same register at another poll period')
        expect('MB:REGBI', 'NonZero', 'bi on a register without bit=: non-zero is 1')
        put('MB:LO0', 4321)
        check(server_cmd(server, 'get HR 0') == 'HR 0 = 4321', 'write into a polled register')
        expect('MB:U16', 4321, 'the polled input sees the write')
        put('MB:LO0', 1234)
        put('MB:LOBAD', 1)
        ok, last = wait_for('MB:LOBAD', lambda v, s, m: s == 3)
        check(ok and (proto == 'ca' or 'WRITE' in last[2]), 'write to a missing register: INVALID/WRITE', last)
        put('MB:COIL', 'Off')
        check(server_cmd(server, 'get COIL 7') == 'COIL 7 = 0', 'bo Off on a coil')
        expect('MB:COILBI', 'Off', 'bi on a coil follows the coil')
        put('MB:COIL', 'On')
        expect('MB:COILBI', 'On', 'bi on a coil: On')


        # ---- connection lost and restored -------------------------------------------
        server_cmd(server, 'mute on')
        ok, last = wait_for('MB:U16', lambda v, s, m: s == 3, 5)
        check(ok and last[2].startswith('COMM'), 'device silent -> INVALID/COMM on inputs', last)
        check(last[0] == 1234, 'value kept while the device is away', last)
        r = put('MB:LO', 99)
        time.sleep(0.3)
        _, sev, _m = read('MB:LO')
        check(sev == 3, 'write while disconnected -> INVALID alarm', (sev, _m))
        server_cmd(server, 'mute off')
        expect('MB:U16', 1234, 'device back -> NO_ALARM without restarting the IOC', sev=0)
        check(server_cmd(server, 'get HR 30') == 'HR 30 = 17', 'refused write was not queued for later')

        server.kill()
        server.wait()
        ok, last = wait_for('MB:F32', lambda v, s, m: s == 3, 5)
        check(ok, 'server killed -> INVALID', last)
        server = start_server()
        server_cmd(server, 'set IR 0 2.5 FLOAT32 CDAB')
        expect('MB:F32', 2.5, 'server restarted -> reconnect and new value', sev=0)

        # ---- shell -------------------------------------------------------------------
        iocp.stdin.write('dbior "Modbus TCP"\n')
        iocp.stdin.flush()
        time.sleep(0.5)
    finally:
        try:
            iocp.stdin.write('exit\n')
            iocp.stdin.flush()
            out = iocp.communicate(timeout=10)[0]
        except Exception:
            iocp.kill()
            out = iocp.communicate()[0]
        server.kill()
    # A numeric record on a bit table (coils) is refused at start-up.
    bad = os.path.join(scratch, 'bad.db')
    open(bad, 'w').write('record(longin, "MB:COILNUM") { field(DTYP, "Modbus TCP") '
                         'field(INP, "%s table=COIL addr=7") }\n' % H)
    r = subprocess.run([ioc, bad, dbd], input='exit\n', capture_output=True, text=True, env=env, timeout=20)
    check('initialization failed' in r.stdout + r.stderr, 'longin on a coil table refused at start-up',
          (r.stdout + r.stderr)[-300:])
    check(re.search(r'127\.0\.0\.1:%d\s+connected' % MB_PORT, out) is not None and
          re.search(r'127\.0\.0\.1:%d\s+NOT connected' % DEAD_PORT, out) is not None,
          'dbior "Modbus TCP" lists both connections and their state', out[-800:])
    if failures:
        print('ModbusTest: FAIL (%d of %d checks, %s)' % (len(failures), checks[0], proto.upper()))
        print(out[-2000:])
        sys.exit(1)
    print('ModbusTest: PASS (%d checks over %s: 10 record types, 7 data types and 3 word orders, '
          'I/O Intr, writes, readback, exceptions, lost/restored device)' % (checks[0], proto.upper()))


main()
