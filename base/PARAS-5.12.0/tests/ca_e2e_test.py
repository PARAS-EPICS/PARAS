#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
End-to-end Channel Access test: starts CAServerDemo on tests/db/ca_e2e.db and
talks to it over loopback with tools/ca_client.py (a libca-style client).

    python3 tests/ca_e2e_test.py <CAServerDemo> <support.dbd>
    python3 tests/ca_e2e_test.py --target HOST[:PORT] [--beacons]

The second form tests an IOC that is already running somewhere else: the
FreeRTOS simulator, RTEMS in QEMU, or a board. That IOC must have loaded
tests/db/ca_e2e.db, freshly started (the checks expect the database's initial
values). --beacons also listens for beacons on UDP 5065 (needs a network
that carries the IOC's broadcasts to this host, e.g. a TAP or a real LAN).

The DBR_CTRL expectations for the LIM:* records are the values EPICS 7
softIoc returned for the same records (caget -d DBR_CTRL_DOUBLE /
DBR_CTRL_LONG), so PARAS must answer CA clients exactly like an EPICS IOC.

Ports 15064/15065 keep the test away from any real IOC on the machine.
"""
import math
import os
import socket
import struct
import subprocess
import tempfile
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'tools'))
import ca_client as ca  # noqa: E402

PORT, BEACON_PORT = 15064, 15065
HOST = '127.0.0.1'
EPICS_EPOCH = 631152000
failures = []


def check(cond, what):
    if not cond:
        failures.append(what)
        print('FAIL:', what)


def near(a, b, tol=1e-9):
    if isinstance(a, float) and math.isnan(a):
        return isinstance(b, float) and math.isnan(b)
    return abs(a - b) <= tol


NAN = float('nan')
# From EPICS 7 softIoc (caget -d DBR_CTRL_*) on limits_test.db. The records
# are never processed: STAT UDF with SEVR = UDFS, INVALID by default ("the
# initial severity of the record being undefined after the IOC boots",
# dbCommon UDFS). PARAS before 5.11.0 gave NO_ALARM here.
GOLDEN = {
    'LIM:AI': (ca.DBR_CTRL_DOUBLE, dict(value=42.5, status=17, severity=3, units='mm', precision=3,
               lower_disp=0, upper_disp=100, lower_alarm=10, lower_warning=20, upper_warning=80,
               upper_alarm=90, lower_ctrl=0, upper_ctrl=100)),
    'LIM:AO': (ca.DBR_CTRL_DOUBLE, dict(value=5.25, status=17, severity=3, units='V', precision=2,
               lower_disp=-10, upper_disp=10, lower_alarm=-9.5, lower_warning=-7.5, upper_warning=7.5,
               upper_alarm=9.5, lower_ctrl=-8, upper_ctrl=8)),
    'LIM:AI_NOLIMITS': (ca.DBR_CTRL_DOUBLE, dict(value=1.5, status=17, severity=3, units='A', precision=1,
                        lower_disp=0, upper_disp=0, lower_alarm=NAN, lower_warning=NAN,
                        upper_warning=NAN, upper_alarm=NAN, lower_ctrl=0, upper_ctrl=0)),
    'LIM:LI': (ca.DBR_CTRL_LONG, dict(value=500, status=17, severity=3, units='counts',
               lower_disp=0, upper_disp=1000, lower_alarm=50, lower_warning=100, upper_warning=900,
               upper_alarm=950, lower_ctrl=0, upper_ctrl=1000)),
    'LIM:LO': (ca.DBR_CTRL_LONG, dict(value=25, status=17, severity=3, units='steps',
               lower_disp=-200, upper_disp=200, lower_alarm=0, lower_warning=0, upper_warning=0,
               upper_alarm=0, lower_ctrl=-150, upper_ctrl=150)),
}


def client():
    return ca.CAClient(HOST, PORT, timeout=3.0).open()


# ---------------------------------------------------------------------------
def test_beacons(sock):
    ids = []
    deadline = time.time() + 2.0
    while time.time() < deadline and len(ids) < 3:
        try:
            data, _ = sock.recvfrom(64)
        except socket.timeout:
            continue
        cmd, size, minor, port, bid, addr = struct.unpack('>HHHHII', data[:16])
        check(cmd == 13 and size == 0, 'beacon is CA_PROTO_RSRV_IS_UP')
        check(minor == 13 and port == PORT, 'beacon carries minor 13 and TCP port')
        ids.append(bid)
    if HOST != '127.0.0.1':
        check(len(ids) >= 1, 'beacons received from the target')
        return
    check(len(ids) >= 3, 'at least 3 beacons in the first 2 s (20 ms, doubling)')
    check(ids == sorted(ids) and len(set(ids)) == len(ids), 'beacon IDs increase')


def test_search():
    c = ca.CAClient(HOST, PORT, timeout=0.9)
    r = c.search('LIM:AI')
    check(r is not None and r != 'NOT_FOUND' and r[1] == PORT and r[2] == 13,
          'search LIM:AI answered with TCP port and minor 13')
    check(c.search('LIM:AI.EGU') not in (None, 'NOT_FOUND'), 'search answers a field channel')
    check(c.search('NO:SUCH:PV') is None, 'unknown PV with DONT_REPLY gets no answer')
    check(c.search('NO:SUCH:PV', reply=ca.DO_REPLY) == 'NOT_FOUND', 'unknown PV with DO_REPLY gets NOT_FOUND')
    check(c.search('LIM:AI.NOSUCH') is None, 'unknown field is not served')
    check(c.search('LIM:AI.DRVH') is None, 'ai has no DRVH (as in EPICS)')
    # Garbage datagram: ignored, server keeps answering.
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.sendto(b'\xff' * 7, (HOST, PORT))
    s.sendto(struct.pack('>HHHHII', 6, 0x2000, 5, 13, 1, 1), (HOST, PORT))  # truncated
    s.close()
    check(c.search('LIM:AO') not in (None, 'NOT_FOUND'), 'server answers after malformed datagrams')


def test_golden_ctrl():
    c = client()
    for name, (dtype, want) in GOLDEN.items():
        ch = c.connect(name)
        got = c.get(ch, dtype)
        for key, value in want.items():
            have = got['value'][0] if key == 'value' else got.get(key)
            ok = (have == value) if isinstance(value, str) else near(float(have), float(value))
            check(ok, '%s %s: EPICS %r, PARAS %r' % (name, key, value, have))
    c.close()


def test_channels_and_fields():
    c = client()
    ai = c.connect('LIM:AI')
    check(ai.native_type == ca.DBR_DOUBLE and ai.count == 1 and ai.rights == 3, 'LIM:AI: DOUBLE, 1, read+write')
    check(getattr(ai, 'rights_before_create', False), 'ACCESS_RIGHTS arrives before CREATE_CHAN')
    check(c.connect('LIM:LI').native_type == ca.DBR_LONG, 'longin is DBF_LONG')
    bo = c.connect('CA:BO')
    check(bo.native_type == ca.DBR_ENUM, 'bo is DBF_ENUM')
    wf = c.connect('CA:WF')
    check(wf.native_type == ca.DBR_DOUBLE and wf.count == 8, 'waveform is DOUBLE x NELM')
    try:
        c.connect('NO:SUCH:PV')
        check(False, 'unknown PV must fail')
    except ca.CAError:
        pass

    def field(name, dtype=None):
        ch = c.connect(name)
        return ch, c.get(ch, dtype)['value'][0]

    egu, v = field('LIM:AI.EGU')
    check(egu.native_type == ca.DBR_STRING and egu.rights == 1 and v == 'mm', '.EGU is a read-only string')
    check(field('LIM:AI.DESC')[1] == 'ai with display and alarm limits', '.DESC')
    check(field('LIM:AI.PREC')[1] == 3, '.PREC')
    check(field('LIM:AI.HOPR')[1] == 100 and field('LIM:AI.LOPR')[1] == 0, '.HOPR/.LOPR')
    check(field('LIM:AO.DRVH')[1] == 8 and field('LIM:AO.DRVL')[1] == -8, '.DRVH/.DRVL on ao')
    check(field('LIM:AI.HIHI')[1] == 90 and field('LIM:AI.LOLO')[1] == 10, '.HIHI/.LOLO')
    check(field('LIM:AI.HYST')[1] == 0.5, '.HYST')
    check(field('LIM:LI.HIGH')[1] == 900, 'longin .HIGH')
    check(field('LIM:AI.HHSV', ca.DBR_STRING)[1] == 'MAJOR', '.HHSV as string')
    check(field('LIM:AI.HSV', ca.DBR_STRING)[1] == 'MINOR', '.HSV as string')
    check(field('LIM:AI.STAT', ca.DBR_STRING)[1] == 'UDF', '.STAT as string')
    check(field('LIM:AI.SEVR', ca.DBR_STRING)[1] == 'INVALID', '.SEVR as string (UDFS)')
    check(field('LIM:AI.NAME')[1] == 'LIM:AI', '.NAME')
    check(field('LIM:AI.RTYP')[1] == 'ai', '.RTYP')
    check(field('LIM:AI.DTYP')[1] == 'Soft Channel', '.DTYP')
    check(field('CA:BO.ONAM')[1] == 'Open', 'bo .ONAM')
    check(field('CA:NODTYP.DTYP')[1] == 'Soft Channel', 'record without DTYP uses Soft Channel')
    check(field('CA:NODTYP')[1] == 2.5, 'record without DTYP loads its VAL')
    check(field('CA:WF.NELM')[1] == 8, 'waveform .NELM')
    check(c.get(ai, ca.DBR_CLASS_NAME)['value'] == 'ai', 'DBR_CLASS_NAME')
    check(c.get(ai, ca.DBR_STRING)['value'][0] == '42.500', 'DBR_STRING uses PREC')
    sts = c.get(c.connect('LIM:AI'), ca.DBR_STS_STRING)
    check(sts['status'] == 17 and sts['value'][0] == '42.500', 'DBR_STS_STRING')
    enum = c.get(bo, ca.DBR_GR_ENUM)
    check(enum['strs'] == ['Closed', 'Open'], 'DBR_GR_ENUM state strings')
    c.close()


def test_puts():
    c = client()
    now = time.time() - EPICS_EPOCH
    ao = c.connect('LIM:AO')
    check(c.put(ao, 3.5) == ca.ECA_NORMAL, 'put-notify ao')
    t = c.get(ao, ca.DBR_TIME_DOUBLE)
    check(t['value'][0] == 3.5, 'ao reads back 3.5')
    check(t['status'] == 0 and t['severity'] == 0, 'processing clears UDF')
    check(abs(t['secPastEpoch'] - now) < 60, 'time stamp in EPICS epoch (%d vs %d)' % (t['secPastEpoch'], now))
    check(c.put(ao, '4.25', ca.DBR_STRING) == ca.ECA_NORMAL and c.get(ao)['value'][0] == 4.25, 'string put to ao')
    # caput sends DBR_STRING, count 1, as a short payload and a plain WRITE.
    c.put(ao, '6', ca.DBR_STRING, notify=False)
    c.echo()
    check(c.get(ao)['value'][0] == 6.0 and not c.errors, 'caput-style short string WRITE (libca)')
    c.put(ao, 10.0)
    check(c.get(ao)['value'][0] == 8.0, 'ao put above DRVH 8 is clamped to 8 (EPICS)')
    check(c.put(ao, '4.5', ca.DBR_STRING, full_strings=True) == ca.ECA_NORMAL and
          c.get(ao)['value'][0] == 4.5, 'full 40-byte string element also accepted')

    lo = c.connect('LIM:LO')
    check(c.put(lo, 77, ca.DBR_LONG) == ca.ECA_NORMAL and c.get(lo)['value'][0] == 77, 'long put')
    check(c.put(lo, 12.9, ca.DBR_DOUBLE) == ca.ECA_NORMAL and c.get(lo)['value'][0] == 12, 'double put to longout truncates')

    bo = c.connect('CA:BO')
    check(c.put(bo, 'Open', ca.DBR_STRING) == ca.ECA_NORMAL and c.get(bo)['value'][0] == 1, 'enum put by state name')
    check(c.get(bo, ca.DBR_STRING)['value'][0] == 'Open', 'enum reads as string')
    check(c.put(bo, 0, ca.DBR_ENUM) == ca.ECA_NORMAL and c.get(bo)['value'][0] == 0, 'enum put by index')
    check(c.put(bo, 5, ca.DBR_ENUM) == 160, 'enum index out of range refused (ECA_PUTFAIL)')
    check(c.put(bo, 'Maybe', ca.DBR_STRING) == 400, 'unknown state name: ECA_NOCONVERT')

    wf = c.connect('CA:WF')
    check(c.put(wf, [1.5, 2.5, 3.5]) == ca.ECA_NORMAL, 'waveform put')
    got = c.get(wf, ca.DBR_DOUBLE, 0)
    check(got['value'] == [1.5, 2.5, 3.5], 'dynamic-size get returns the 3 elements written')
    check(c.get(c.connect('CA:WF.NORD'))['value'][0] == 3, '.NORD after put')
    check(c.put(wf, [float(i) for i in range(10)]) == 176 and
          c.get(wf, ca.DBR_DOUBLE, 0)['value'] == [1.5, 2.5, 3.5],
          'put longer than NELM refused (ECA_BADCOUNT), the waveform unchanged')
    check(c.put(wf, [float(i) for i in range(1000)]) == 176 and c.get(wf, ca.DBR_DOUBLE, 0)['value'] == [1.5, 2.5, 3.5],
          '1000 elements to NELM 8: refused, the waveform unchanged')
    # Beyond the largest message the server takes: that connection is closed
    # (as EPICS RSRV does), the IOC carries on and other clients are served.
    big = client()
    try:
        big.put(big.connect('CA:WF'), [float(i) for i in range(100000)])
        closed = False
    except ca.CAError:
        closed = True
    check(closed, '800 kB write: the connection is closed')
    fresh = client()
    check(c.get(wf, ca.DBR_DOUBLE, 0)['value'] == [1.5, 2.5, 3.5] and
          fresh.get(fresh.connect('CA:WF'), ca.DBR_DOUBLE, 0)['value'] == [1.5, 2.5, 3.5],
          'after it: the IOC still serves, the waveform unchanged')
    check(c.put(wf, [float(i) for i in range(8)]) == ca.ECA_NORMAL and
          len(c.get(wf, ca.DBR_DOUBLE, 0)['value']) == 8, 'put of exactly NELM elements accepted')

    egu = c.connect('LIM:AI.EGU')
    check(c.put(egu, 'm', ca.DBR_STRING) == 376, 'field channels are read-only (ECA_NOWTACCESS)')

    # Plain WRITE (no notify) that fails: reported as a CA_PROTO_ERROR.
    c.put(bo, 9, ca.DBR_ENUM, notify=False)
    c.echo()
    check(any(e[1] == 160 for e in c.errors), 'failed WRITE raises an exception (ECA_PUTFAIL)')
    c.close()


def no_event(c, sub, wait=0.6):
    try:
        c.next_event(sub, timeout=wait)
        return False
    except socket.timeout:
        return True


def test_strings():
    """stringin / stringout over CA (DBF_STRING)."""
    c = client()
    si = c.connect('CA:SI')
    check(si.native_type == ca.DBR_STRING and si.count == 1, 'stringin is DBF_STRING')
    check(c.get(si)['value'][0] == 'Hello PVA', 'stringin VAL from the database')
    check(c.get(c.connect('CA:SI.DESC'))['value'][0] == 'String input', 'stringin .DESC')
    check(c.get(c.connect('CA:SI_INP'))['value'][0] == 'from INP', 'stringin: constant INP sets VAL')
    check(c.get(si, ca.DBR_STS_STRING)['status'] == 17, 'stringin starts in UDF')

    so = c.connect('CA:SO')
    check(so.native_type == ca.DBR_STRING and so.rights == 3, 'stringout is a writable DBF_STRING')
    check(c.get(so)['value'][0] == 'Hello World', 'stringout VAL from the database')
    sub = c.subscribe(so, ca.DBR_TIME_STRING, 1, ca.DBE_VALUE)
    c.next_event(sub)
    check(c.put(so, 'changed') == ca.ECA_NORMAL, 'caput-style string put')
    check(c.get(so)['value'][0] == 'changed', 'stringout reads back the put')
    _, e = c.next_event(sub)
    check(e['value'][0] == 'changed' and e['status'] == 0, 'monitor: new string, UDF cleared')
    check(c.put(so, 'changed') == ca.ECA_NORMAL, 'put of the same string')
    check(no_event(c, sub, 0.5), 'unchanged string: no value event')
    long_text = 'x' * 60
    check(c.put(so, long_text) == ca.ECA_NORMAL and len(c.get(so)['value'][0]) == 39,
          'string longer than 39 characters is cut to 39 (MAX_STRING_SIZE)')
    check(c.put(so, 3.25, ca.DBR_DOUBLE) == ca.ECA_NORMAL and c.get(so)['value'][0] == '3.250000',
          'number put to a string record: 6 digits, as EPICS (3.250000)')
    c.put(so, '2.5')
    check(c.get(so, ca.DBR_DOUBLE)['value'][0] == 2.5, 'numeric string reads as DBR_DOUBLE')
    c.put(so, 'text')
    h, _ = c.get_raw(so, ca.DBR_DOUBLE, 1)
    check(h[4] == 400, 'non-numeric string as DBR_DOUBLE: ECA_NOCONVERT')
    c.close()


def test_conversions_mbb():
    """ai/ao conversions, DRVH/DRVL, mbbi/mbbo/mbbiDirect/mbboDirect (2.1.0)."""
    c = client()

    def g(name, dtype=None):
        return c.get(c.connect(name), dtype)['value'][0]

    check(near(g('CNV:AI_SLOPE'), 2048 * 0.01 - 10), 'ai Raw Soft Channel, LINR SLOPE: 10.48')
    check(g('CNV:AI_SLOPE.RVAL') == 2048 and g('CNV:AI_SLOPE.LINR', ca.DBR_STRING) == 'SLOPE',
          'ai .RVAL and .LINR')
    check(near(g('CNV:AI_ASLO'), (100 + 5) * 2 + 1), 'ai ROFF/ASLO/AOFF: 211')
    check(near(g('CNV:AI_SLOPE.ESLO'), 0.01) and near(g('CNV:AI_SLOPE.EOFF'), -10), 'ai .ESLO .EOFF')

    ao = c.connect('CNV:AO')
    check(c.put(ao, 2.5) == ca.ECA_NORMAL and g('CNV:AO.RVAL') == 1250, 'ao RVAL = (2.5+10)/0.01')
    check(c.put(ao, 9.0) == ca.ECA_NORMAL and c.get(ao)['value'][0] == 5.0, 'ao clamped to DRVH')
    check(g('CNV:AO.RVAL') == 1500, 'ao RVAL of the clamped value')
    c.put(ao, -9.0)
    check(c.get(ao)['value'][0] == -5.0, 'ao clamped to DRVL')
    lo = c.connect('CNV:LO')
    c.put(lo, 150, ca.DBR_LONG)
    check(c.get(lo)['value'][0] == 100, 'longout clamped to DRVH')

    m = c.connect('MBB:MBBI')
    d = c.get(m, ca.DBR_CTRL_ENUM)
    check(m.native_type == ca.DBR_ENUM and d['strs'] == ['Zero', 'One', 'Two', 'Three'], 'mbbi enum strings')
    check(d['value'][0] == 3 and d['severity'] == 2 and d['status'] == 7,
          'mbbi raw 0x30, NOBT 2, SHFT 4 -> state 3, STATE MAJOR')
    check(g('MBB:MBBI', ca.DBR_STRING) == 'Three' and g('MBB:MBBI.THST') == 'Three', 'mbbi state string, .THST')
    check(g('MBB:MBBI.THVL') == 3 and g('MBB:MBBI.THSV', ca.DBR_STRING) == 'MAJOR', 'mbbi .THVL .THSV')
    check(g('MBB:MBBI.NOBT') == 2 and g('MBB:MBBI.SHFT') == 4, 'mbbi .NOBT .SHFT')
    check(g('MBB:MBBI_SOFT', ca.DBR_STRING) == 'Open', 'mbbi Soft Channel: constant INP 1 -> Open')

    mo = c.connect('MBB:MBBO')
    sub = c.subscribe(mo, ca.DBR_STS_ENUM, 1, ca.DBE_VALUE | ca.DBE_ALARM)
    c.next_event(sub)
    check(c.put(mo, 'High', ca.DBR_STRING) == ca.ECA_NORMAL, 'mbbo put by state name')
    _, e = c.next_event(sub)
    check(e['value'][0] == 2 and e['severity'] == 1 and e['status'] == 7, 'mbbo state 2, STATE MINOR (monitor)')
    check(g('MBB:MBBO.RVAL') == 30 << 1, 'mbbo RVAL = TWVL << SHFT')
    check(c.put(mo, 0, ca.DBR_ENUM) == ca.ECA_NORMAL and g('MBB:MBBO.RVAL') == 10 << 1, 'mbbo put by index')
    check(c.put(mo, 16, ca.DBR_ENUM) == 160, 'mbbo index 16 refused (ECA_PUTFAIL)')

    md = c.connect('MBB:MBBID')
    check(md.native_type == ca.DBR_LONG and c.get(md)['value'][0] == 0xA5, 'mbbiDirect raw 0xA5')
    check([g('MBB:MBBID.B%X' % b) for b in range(8)] == [1, 0, 1, 0, 0, 1, 0, 1], 'mbbiDirect bits B0..B7')
    check(c.connect('MBB:MBBID.B0').rights == 1, 'mbbiDirect bits are read-only')
    b3 = c.connect('MBB:MBBOD.B3')
    check(b3.rights == 3 and c.put(b3, 1, ca.DBR_CHAR) == ca.ECA_NORMAL, 'mbboDirect .B3 is writable')
    check(g('MBB:MBBOD') == 8 and g('MBB:MBBOD.RVAL') == 8 << 2, 'mbboDirect VAL 8, RVAL << SHFT')
    c.put(c.connect('MBB:MBBOD.B1F'), 1, ca.DBR_CHAR)
    check(g('MBB:MBBOD.B1F') == 1 and g('MBB:MBBOD.B3') == 1, 'mbboDirect bit 31 set, bit 3 kept')
    c.put(b3, 0, ca.DBR_CHAR)
    check(g('MBB:MBBOD.B3') == 0, 'mbboDirect bit cleared')
    c.close()


def test_links():
    """Database links and calc/calcout/fanout/dfanout/seq (2.2.0)."""
    c = client()

    def g(name, dtype=None):
        return c.get(c.connect(name), dtype)

    def v(name):
        return g(name)['value'][0]

    def put(name, value, dtype=None):
        return c.put(c.connect(name), value, dtype)

    def proc(name):
        return put(name + '.PROC', 1, ca.DBR_CHAR)

    def settle():
        time.sleep(0.3)   # CP processing runs on the IOC worker task

    put('LNK:SRC', 3); settle()
    check(v('LNK:CALC') == 3 * 2 + 10, 'CP input: calc recomputed when its source changes')
    put('LNK:SRC2', 20); settle()
    check(v('LNK:CALC') == 16, 'NPP input: changing it does not process the calc')
    put('LNK:SRC', 4); settle()
    check(v('LNK:CALC') == 4 * 2 + 20, 'CP again, with the new NPP value')

    check(v('LNK:SIGNED') == 4, 'calcout B?A:(-A) with B=1 (Danfysik CURRENT_RB)')
    put('LNK:POL', 0); settle()
    check(v('LNK:SIGNED') == -4, 'second CP input: sign flips')

    check(v('LNK:DEST') == 0, 'calcout When Zero: nothing written while A != 0')
    put('LNK:SRC', 0); settle()
    check(v('LNK:DEST') == 42, 'calcout When Zero, Use OCAL: OUT PP writes 42')
    check(g('LNK:CO.OVAL')['value'][0] == 42 and g('LNK:CO.OOPT')['value'][0] == 'When Zero',
          'calcout .OVAL and .OOPT')

    put('LNK:AOUT', 7.5)
    check(v('LNK:DEST2') == 7.5, 'ao OUT link with PP: target written and processed')

    put('LNK:SRC2', 7)
    proc('LNK:CALC_PP')
    check(v('LNK:AI') == 7 and v('LNK:CALC_PP') == 7.5, 'PP input processes the passive ai, which reads its own INP link')
    put('LNK:SRC2', 8)
    check(put('LNK:CALC_PP', 100.0) == ca.ECA_NORMAL and v('LNK:CALC_PP') == 8.5,
          'put to a calc VAL: processing recomputes from fresh inputs')
    check(g('LNK:CALC.CALC')['value'][0] == 'A*2+B' and g('LNK:CALC.INPA')['value'][0] == 'LNK:SRC CP',
          '.CALC and .INPA as text')
    a = c.connect('LNK:CALCA.A')
    check(a.rights == 3 and c.put(a, 5.0) == ca.ECA_NORMAL and v('LNK:CALCA') == 15,
          'writing calc .A processes the record (A*3)')
    put('LNK:CALC.A', 50.0)
    check(v('LNK:CALC.A') != 50,
          'a written A is replaced by INPA when INPA is a database link (as EPICS)')

    proc('LNK:FAN'); proc('LNK:FAN')
    check(v('LNK:F1') == 0 and v('LNK:F2') == 2, 'fanout SELM Specified, SELN=2 from SELL: only LNK2')
    put('LNK:SEL', 1)
    proc('LNK:FAN')
    check(v('LNK:F1') == 1 and v('LNK:F2') == 2, 'fanout SELN=1: only LNK1')
    check(g('LNK:FAN.SELN')['value'][0] == 1, 'fanout .SELN')

    put('LNK:SRC', 6)
    proc('LNK:DFAN')
    check(v('LNK:D1') == 6 and v('LNK:D2') == 6, 'dfanout closed_loop: DOL value to OUTA and OUTB')
    put('LNK:DFAN_SUP', 3.25)
    check(v('LNK:D3') == 3.25, 'dfanout supervisory: client VAL to OUTA')

    put('LNK:SRC', 9)
    put('LNK:S2', 0)
    proc('LNK:SEQ')
    check(v('LNK:S1') == 5 and v('LNK:S2') == 0, 'seq: LNK1 written at once, LNK2 not yet')
    time.sleep(0.6)
    check(v('LNK:S2') == 9, 'seq: LNK2 written after DLY2 (0.3 s)')

    proc('LNK:MS')
    s = g('LNK:MS', ca.DBR_STS_DOUBLE)
    check(s['value'][0] == 10 and s['severity'] == 2 and s['status'] == 14, 'MS link: MAJOR LINK alarm from the source')
    proc('LNK:SEVR')
    check(v('LNK:SEVR') == 2, 'link to .SEVR')
    proc('LNK:BAD')
    s = g('LNK:BAD', ca.DBR_STS_DOUBLE)
    check(s['severity'] == 3 and s['status'] == 14, 'unresolved link: INVALID LINK alarm')
    c.close()


def test_monitors():
    a, b = client(), client()
    ao_a = a.connect('LIM:AO')
    sub = a.subscribe(ao_a, ca.DBR_TIME_DOUBLE, 1, ca.DBE_VALUE | ca.DBE_ALARM)
    eca, first = a.next_event(sub)
    check(eca == ca.ECA_NORMAL and first is not None, 'monitor sends the current value at once')
    ao_b = b.connect('LIM:AO')
    b.put(ao_b, 6.75)
    eca, upd = a.next_event(sub)
    check(upd is not None and upd['value'][0] == 6.75, 'update from another client reaches the monitor')

    # Alarm-only monitor: only STAT/SEVR changes are sent.
    al_a = a.connect('CA:ALARM')
    al_b = b.connect('CA:ALARM')
    asub = a.subscribe(al_a, ca.DBR_STS_DOUBLE, 1, ca.DBE_ALARM)
    a.next_event(asub)                       # initial: UDF
    b.put(al_b, 50)
    _, e1 = a.next_event(asub)
    check(e1['status'] == 0, 'UDF -> NO_ALARM is an alarm event')
    b.put(al_b, 60)                          # no alarm change
    b.put(al_b, 95)                          # HIHI, MAJOR
    _, e2 = a.next_event(asub)
    check(e2['status'] == 3 and e2['severity'] == 2 and e2['value'][0] == 95,
          'next alarm event is HIHI/MAJOR (60 was skipped)')

    a.unsubscribe(ao_a, sub, ca.DBR_TIME_DOUBLE, 1)
    while True:
        eca, last = a.next_event(sub)
        if last is None:
            break
    check(True, 'cancel ends with an empty EVENT_ADD')
    b.put(ao_b, 7.0)
    a.echo()
    check(not any(h[5] == sub for h, _ in a.events), 'no update after cancel')

    # Waveform monitor with dynamic size.
    wf = a.connect('CA:WF')
    wsub = a.subscribe(wf, ca.DBR_DOUBLE, 0, ca.DBE_VALUE)
    a.next_event(wsub)
    b.put(b.connect('CA:WF'), [9.0, 8.0])
    _, w = a.next_event(wsub)
    check(w['value'] == [9.0, 8.0], 'dynamic-size waveform monitor sends 2 elements')
    a.close()
    b.close()


def test_fanout():
    """Updates that come from the scanner and from forward links reach CA
    monitors through MonitorFanout (not through the CA put path)."""
    c = client()
    sc = c.connect('CA:SCANNED')
    sub = c.subscribe(sc, ca.DBR_TIME_DOUBLE, 1, ca.DBE_VALUE)
    c.next_event(sub)
    stamps = []
    for _ in range(4):
        _, e = c.next_event(sub, timeout=2.0)
        stamps.append((e['secPastEpoch'], e['nsec']))
    check(len(stamps) == 4 and stamps == sorted(stamps) and len(set(stamps)) == 4,
          'scanned record: 4 updates with increasing time stamps')

    other = client()
    dst = c.connect('CA:FL_DST')
    dsub = c.subscribe(dst, ca.DBR_TIME_DOUBLE, 1, ca.DBE_VALUE | ca.DBE_ALARM)
    _, before = c.next_event(dsub)
    check(other.put(other.connect('CA:FL_SRC'), 3.0) == ca.ECA_NORMAL, 'put to forward-link source')
    _, after = c.next_event(dsub, timeout=2.0)
    check(after is not None and (after['secPastEpoch'], after['nsec']) > (before['secPastEpoch'], before['nsec']),
          'forward-linked record processed: monitor update with a new time stamp')
    c.unsubscribe(sc, sub, ca.DBR_TIME_DOUBLE, 1)
    other.close()
    c.close()


def test_deadbands():
    """MDEL/ADEL and alarm events with EPICS semantics (raised by PARASIOC,
    filtered per subscription mask)."""
    c = client()
    # Constant scanned record: one alarm event (UDF -> NO_ALARM), then silence.
    const = c.connect('CA:SCAN_CONST')
    sub = c.subscribe(const, ca.DBR_TIME_DOUBLE, 1, ca.DBE_VALUE | ca.DBE_ALARM)
    c.next_event(sub)                       # current value on subscribe
    time.sleep(0.5)                         # first scan(s) happen
    c.echo()
    events = [e for e in c.events if e[0][5] == sub]
    c.events = [e for e in c.events if e[0][5] != sub]
    check(len(events) <= 1, 'constant scanned record: at most the UDF-clearing event (%d)' % len(events))
    check(no_event(c, sub, 1.0), 'constant scanned record posts nothing at MDEL 0 (10 scans)')
    c.unsubscribe(const, sub, ca.DBR_TIME_DOUBLE, 1)

    # MDEL 5 / ADEL 10 on CA:DEADBAND (starts at 0).
    other = client()
    db_w = other.connect('CA:DEADBAND')
    db = c.connect('CA:DEADBAND')
    vsub = c.subscribe(db, ca.DBR_DOUBLE, 1, ca.DBE_VALUE)
    lsub = c.subscribe(db, ca.DBR_DOUBLE, 1, ca.DBE_LOG)
    c.next_event(vsub)
    c.next_event(lsub)

    def put(v):
        check(other.put(db_w, v) == ca.ECA_NORMAL, 'put %g' % v)

    put(3)                                  # |3-0| <= 5: nothing
    check(no_event(c, vsub, 0.4) and no_event(c, lsub, 0.1), 'change within MDEL: no event')
    put(5.5)                                # > 5: value; <= 10: no log
    check(c.next_event(vsub)[1]['value'][0] == 5.5, 'past MDEL: value event')
    check(no_event(c, lsub, 0.4), 'within ADEL: no log event')
    put(9)                                  # |9-5.5| = 3.5: nothing
    check(no_event(c, vsub, 0.4), 'value event needs another move past MDEL from 5.5')
    put(11)                                 # 5.5 > 5 and 11 > 10
    check(c.next_event(vsub)[1]['value'][0] == 11, 'value event at 11')
    check(c.next_event(lsub)[1]['value'][0] == 11, 'past ADEL: log event at 11')
    other.close()
    c.close()


def test_errors():
    c = client()
    ai = c.connect('LIM:AI')
    h, _ = c.get_raw(ai, 99, 1)
    check(h[4] == 114, 'bad DBR type: ECA_BADTYPE in the read reply')
    h, _ = c.get_raw(ai, ca.DBR_DOUBLE, 2)
    check(h[4] == 176, 'count above element count: ECA_BADCOUNT')
    c.send(ca.header(15, 0, ca.DBR_DOUBLE, 1, 0xDEAD, 77))
    c.echo()
    check(any(e[1] == 410 for e in c.errors), 'unknown SID: ECA_BADCHID exception')
    c.clear(ai)
    c.close()

    # Garbage on a circuit closes that circuit only.
    s = socket.create_connection((HOST, PORT))
    s.recv(16)
    s.sendall(struct.pack('>HHHHII', 1, 0x7FF8, 6, 1, 1, 1))   # payload above the limit
    s.settimeout(2)
    try:
        closed = s.recv(1024) == b''
    except (socket.timeout, ConnectionResetError):
        closed = True
    s.close()
    check(closed, 'oversized request closes the circuit')
    c = client()
    check(c.get(c.connect('LIM:AI'))['value'][0] == 42.5, 'server still serves after a bad circuit')
    c.close()


def test_many_clients():
    errors = []

    def worker(i):
        try:
            c = client()
            ch = c.connect('LIM:AO')
            sub = c.subscribe(ch, ca.DBR_DOUBLE, 1, ca.DBE_VALUE)
            c.next_event(sub)
            for k in range(20):
                c.put(ch, float(i * 100 + k))
            if i % 2:
                c.tcp.close()          # abrupt close with a live subscription
            else:
                c.close()
        except Exception as e:  # noqa: BLE001
            errors.append(repr(e))
    threads = [threading.Thread(target=worker, args=(i,)) for i in range(10)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    check(not errors, '10 concurrent clients: %s' % errors[:2])
    c = client()
    check(c.get(c.connect('LIM:AI'))['value'][0] == 42.5, 'server healthy after client churn')
    c.close()


TESTS = (test_search, test_golden_ctrl, test_channels_and_fields, test_puts, test_strings,
         test_conversions_mbb, test_links,
         test_monitors, test_fanout, test_deadbands, test_errors, test_many_clients)


def run_tests():
    for t in TESTS:
        try:
            t()
        except Exception as e:  # noqa: BLE001
            check(False, '%s raised %r' % (t.__name__, e))


def main_remote(args):
    """Test an IOC that is already running (RTOS simulator, QEMU, board)."""
    global HOST, PORT
    target = args[args.index('--target') + 1]
    HOST, _, port = target.partition(':')
    PORT = int(port) if port else 5064
    if '--beacons' in args:
        beacon = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        beacon.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        beacon.bind(('', 5065))
        beacon.settimeout(16.0)   # beacons slow down to one per 15 s
        test_beacons(beacon)
        beacon.close()
    run_tests()
    if failures:
        print('CAEndToEndTest (target %s): FAIL (%d)' % (target, len(failures)))
        return 1
    print('CAEndToEndTest (target %s): PASS' % target)
    return 0


def main():
    if '--target' in sys.argv:
        return main_remote(sys.argv[1:])
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    server, dbd = sys.argv[1], sys.argv[2]
    beacon = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    beacon.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    beacon.bind(('127.0.0.1', BEACON_PORT))
    beacon.settimeout(0.5)
    env = dict(os.environ, EPICS_CA_SERVER_PORT=str(PORT), EPICS_CA_REPEATER_PORT=str(BEACON_PORT),
               EPICS_CAS_BEACON_ADDR_LIST='127.0.0.1')
    # The IOC's output goes to a file: an unread pipe fills up and blocks the
    # IOC's logging, which freezes the IOC.
    log_file = tempfile.TemporaryFile()
    proc = subprocess.Popen([server, os.path.join(HERE, 'db', 'ca_e2e.db'), dbd], env=env,
                            stdin=subprocess.PIPE, stdout=log_file, stderr=subprocess.STDOUT)
    try:
        test_beacons(beacon)
        run_tests()
    finally:
        proc.stdin.close()      # the IOC shell's stdin: lets its thread end
        proc.terminate()
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            check(False, 'server did not stop within 10 s of SIGTERM')
        beacon.close()
    check(proc.returncode == 0, 'server exit code %r' % proc.returncode)
    if failures:
        log_file.seek(0)
        print(log_file.read().decode(errors='replace')[-3000:])
        print('CAEndToEndTest: FAIL (%d)' % len(failures))
        return 1
    print('CAEndToEndTest: PASS (beacons, search, EPICS-golden DBR_CTRL, fields, puts, '
          'strings, conversions, mbb records, links and calc/fanout/seq, monitors, scan/FLNK fan-out, MDEL/ADEL, errors, 10 concurrent clients)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
