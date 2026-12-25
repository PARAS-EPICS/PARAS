#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
One IOC, both protocols: CAPVAServerDemo on tests/db/ca_e2e.db.

    python3 tests/capva_e2e_test.py <CAPVAServerDemo> <support.dbd>

1. The whole CA end-to-end suite (tests/ca_e2e_test.py --target) runs against
   the combined IOC: CA behaves exactly as in a CA-only image.
2. Cross-protocol checks with tools/pva_client.py and tools/ca_client.py:
   - PVA reads the same records (display/control limits as softIocPVA);
   - a CA put reaches PVA monitors, a PVA put reaches CA monitors, each once;
   - gets through either protocol see the other's puts;
   - scanner updates reach both;
   - both honour MDEL: a constant scanned record and a put of an unchanged
     value update neither (EPICS / QSRV semantics);
   - structure records (tests/db/capva_pva_only.db) are served by PVA only.
Ports 17064 (CA) and 17075/17076 (PVA) keep away from real IOCs and from
tests/ca_e2e_test.py (15064), which make may run at the same time.
"""
import os
import socket
import subprocess
import tempfile
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'tools'))
import ca_client as ca      # noqa: E402
import pva_client as pv     # noqa: E402

CA_PORT, PVA_TCP, PVA_UDP = 17064, 17075, 17076
failures = []


def check(cond, what):
    if not cond:
        failures.append(what)
        print('FAIL:', what)


def updates_within(fn, seconds):
    """Count updates returned by fn(timeout) within `seconds`."""
    n = 0
    end = time.time() + seconds
    while time.time() < end:
        try:
            fn(max(0.05, end - time.time()))
            n += 1
        except (socket.timeout, TimeoutError):
            break
    return n


def test_pva_reads_shared_records():
    p = pv.PVAClient('127.0.0.1', PVA_TCP)
    v = p.get(p.channel('LIM:AI'))
    check(v['display']['limitLow'] == 0 and v['display']['limitHigh'] == 100, 'PVA LIM:AI display limits (softIocPVA: 0..100)')
    check(v['control']['limitLow'] == 0 and v['control']['limitHigh'] == 100, 'PVA LIM:AI control limits (softIocPVA: 0..100)')
    v = p.get(p.channel('LIM:LO'))
    check(v['control']['limitLow'] == -150 and v['control']['limitHigh'] == 150, 'PVA LIM:LO control limits (softIocPVA: -150..150)')
    p.close()


def test_cross_puts():
    pva_mon = pv.PVAClient('127.0.0.1', PVA_TCP)
    msid = pva_mon.channel('XP:AO')
    m = pva_mon.monitor(msid)
    check(pva_mon.next_update(m) == 1.0, 'PVA monitor starts at 1.0')

    c = ca.CAClient('127.0.0.1', CA_PORT).open()
    ch = c.connect('XP:AO')
    sub = c.subscribe(ch, ca.DBR_DOUBLE, 1, ca.DBE_VALUE)
    check(c.next_event(sub)[1]['value'][0] == 1.0, 'CA monitor starts at 1.0')

    # CA put -> PVA monitor (once) and CA monitor.
    check(c.put(ch, 2.5) == ca.ECA_NORMAL, 'CA put 2.5')
    check(pva_mon.next_update(m) == 2.5, 'CA put reaches the PVA monitor')
    check(c.next_event(sub)[1]['value'][0] == 2.5, 'CA put reaches the CA monitor')
    check(updates_within(lambda t: pva_mon.next_update(m, t), 0.6) == 0, 'PVA monitor: one update per CA put')

    # PVA put -> CA monitor and PVA monitor (once).
    pva_put = pv.PVAClient('127.0.0.1', PVA_TCP)
    psid = pva_put.channel('XP:AO')
    check(pva_put.put_double(psid, 7.5) is True, 'PVA put 7.5')
    check(c.next_event(sub)[1]['value'][0] == 7.5, 'PVA put reaches the CA monitor')
    check(pva_mon.next_update(m) == 7.5, 'PVA put reaches the PVA monitor')
    check(updates_within(lambda t: pva_mon.next_update(m, t), 0.6) == 0, 'PVA monitor: one update per PVA put')

    # A put of the value the record already has raises no value event
    # (MDEL 0, as in EPICS), so neither protocol's monitor updates.
    check(pva_put.put_double(psid, 7.5) is True, 'PVA put of the unchanged value 7.5')
    check(updates_within(lambda t: pva_mon.next_update(m, t), 0.6) == 0, 'PVA monitor: no update for an unchanged put')
    check(updates_within(lambda t: c.next_event(sub, t), 0.3) == 0, 'CA monitor: no update for an unchanged put')

    # Gets through each protocol see the other's puts.
    check(c.get(ch)['value'][0] == 7.5, 'CA get after PVA put')
    c.put(ch, 4.25)
    check(pva_put.get(psid, 'value')['value'] == 4.25, 'PVA get after CA put')
    c.close()
    pva_put.close()
    pva_mon.close()


def test_strings_both():
    """A CA put to a stringout reaches PVA (get and monitor)."""
    # The CA suite ran first and wrote CA:SO; both protocols must agree.
    p = pv.PVAClient('127.0.0.1', PVA_TCP)
    sid = p.channel('CA:SO')
    c = ca.CAClient('127.0.0.1', CA_PORT).open()
    so = c.connect('CA:SO')
    check(p.get(sid, 'value')['value'] == c.get(so)['value'][0], 'PVA and CA read the same stringout VAL')
    m = p.monitor(sid)
    p.next_update(m)
    c.put(so, 'from CA')
    check(p.next_update(m) == 'from CA', 'CA string put reaches the PVA monitor')
    check(p.get(sid, 'value')['value'] == 'from CA', 'PVA get after CA string put')
    c.close()
    p.close()


def test_mbb_both():
    """mbbi/mbbo are NTEnum over PVA, DBF_ENUM over CA, with the same states."""
    p = pv.PVAClient('127.0.0.1', PVA_TCP)
    v = p.get(p.channel('MBB:MBBI'))
    check(v['value']['choices'] == ['Zero', 'One', 'Two', 'Three'] and v['value']['index'] == 3,
          'PVA mbbi: NTEnum choices and index')
    check(v['alarm']['severity'] == 2 and v['alarm']['message'] == 'STATE', 'PVA mbbi state alarm')
    check(v['alarm']['status'] == 1, 'PVA alarm status of STATE is DEVICE (1), as QSRV')
    c = ca.CAClient('127.0.0.1', CA_PORT).open()
    c.put(c.connect('MBB:MBBO'), 'Low', ca.DBR_STRING)
    v = p.get(p.channel('MBB:MBBO'))
    check(v['value']['index'] == 1 and v['value']['choices'][1] == 'Low', 'PVA sees the CA mbbo put')
    v = p.get(p.channel('CNV:AI_SLOPE'))
    check(abs(v['value'] - 10.48) < 1e-9, 'PVA reads the converted ai value')
    c.close()
    p.close()


def test_links_both():
    """A PVA put to a source processes its CP calc; PVA and CA monitors see it."""
    p = pv.PVAClient('127.0.0.1', PVA_TCP)
    m = p.monitor(p.channel('LNK:CALC'))
    p.next_update(m)
    c = ca.CAClient('127.0.0.1', CA_PORT).open()
    src2 = c.get(c.connect('LNK:SRC2'))['value'][0]
    psrc = p.channel('LNK:SRC')
    check(p.put_double(psrc, 11.0) is True, 'PVA put to the CP source')
    check(p.next_update(m) == 11 * 2 + src2, 'PVA monitor on the CP calc updates (A*2+B)')
    check(c.get(c.connect('LNK:CALC'))['value'][0] == 11 * 2 + src2, 'CA reads the same calc value')
    c.close()
    p.close()


def test_alarm_status_both():
    """PVA alarm.status uses QSRV's mapping; CA STAT is the EPICS condition."""
    c = ca.CAClient('127.0.0.1', CA_PORT).open()
    c.put(c.connect('LNK:MS.PROC'), 1, ca.DBR_CHAR)
    s = c.get(c.connect('LNK:MS'), ca.DBR_STS_DOUBLE)
    check(s['status'] == 14 and s['severity'] == 2, 'CA: STAT LINK (14), MAJOR')
    p = pv.PVAClient('127.0.0.1', PVA_TCP)
    a = p.get(p.channel('LNK:MS'))['alarm']
    check(a['status'] == 3 and a['message'] == 'LINK', 'PVA: LINK alarm is status RECORD (3)')
    a = p.get(p.channel('LNK:ALARMSRC'))['alarm']
    check(a['status'] == 1 and a['message'] == 'HIHI', 'PVA: HIHI alarm is status DEVICE (1)')
    c.close()
    p.close()


def test_groups():
    """Group PV LLRF:CAV1 (tests/db/group_llrf.db): QSRV-style info(Q:group)."""
    p = pv.PVAClient('127.0.0.1', PVA_TCP)
    sid = p.channel('LLRF:CAV1')
    v = p.get(sid)
    check(set(v.keys()) == {'measurement', 'feedback', 'control', 'status'}, 'group: the four top-level parts')
    check(isinstance(v['measurement']['AMPERR'], float), 'group: +type plain is the value only')
    check(v['measurement']['RPWR']['valueAlarm']['highAlarmLimit'] == 5.0 and
          v['measurement']['RPWR']['display']['units'] == 'kW', 'group: +type scalar carries the record structure')
    check(v['feedback']['PHASEFB']['choices'] == ['Off', 'On'], 'group: bo member as enum')

    ioid = p._id()
    p.req(0x0D, sid, ioid, 0x08, pv.pvreq())
    r = p.expect(0x0D, ioid)
    ok, i = pv.status(r, 5)
    d, _ = pv.rdesc(r, i)
    p.req(0x0D, sid, ioid, 0x44)

    def nxt(t=1.5):
        r = p.expect(0x0D, ioid, deadline=time.time() + t)
        changed, i = pv.bitset(r, 5)
        value, _ = pv.rpartial(r, i, d, changed)
        return value
    nxt()

    c = ca.CAClient('127.0.0.1', CA_PORT).open()
    c.put(c.connect('LLRF:CAV1:RPWR'), 7.0)
    g = nxt()['measurement']['RPWR']
    check(g['value'] == 7.0 and g['alarm']['severity'] == 2 and g['alarm']['message'] == 'HIHI',
          'group update carries the member\'s own HIHI alarm')
    c.put(c.connect('LLRF:CAV1:AMPERR'), 0.5)
    try:
        nxt(0.6)
        check(False, 'a member without +trigger posts no group update')
    except (socket.timeout, TimeoutError):
        pass
    c.put(c.connect('LLRF:CAV1:FPWR'), 3.0)
    g = nxt()['measurement']
    check(g['FPWR'] == 3.0 and g['AMPERR'] == 0.5, '+trigger *: one update with every member (atomic snapshot)')
    c.put(c.connect('LLRF:CAV1:LOOP_PH_SHIFT:SP'), 200.0)
    check(nxt()['control']['LOOP_PH_SHIFT'] == {'setpoint': 180.0, 'readback': 180.0},
          'member DRVH clamp and FLNK readback appear in the group')

    p2 = pv.PVAClient('127.0.0.1', PVA_TCP)
    check(p2.put_path(p2.channel('LLRF:CAV1'), 'control.LOOP_PH_SHIFT.setpoint', 12.5) is True,
          'PVA put to a group leaf with +putorder')
    check(c.get(c.connect('LLRF:CAV1:LOOP_PH_SHIFT:SP'))['value'][0] == 12.5, 'the member record was written')
    check(nxt()['control']['LOOP_PH_SHIFT']['readback'] == 12.5, 'and processed: readback in the group update')
    check(ca.CAClient('127.0.0.1', CA_PORT, timeout=0.6).search('LLRF:CAV1') is None,
          'the group is a PVA structure: CA does not serve it')
    c.close()
    p2.close()
    p.close()


def test_scanner_both():
    c = ca.CAClient('127.0.0.1', CA_PORT).open()
    sub = c.subscribe(c.connect('CA:SCANNED'), ca.DBR_TIME_DOUBLE, 1, ca.DBE_VALUE)
    c.next_event(sub)
    check(updates_within(lambda t: c.next_event(sub, t), 1.0) >= 5, 'CA: scanned record updates (MDEL -1)')
    p = pv.PVAClient('127.0.0.1', PVA_TCP)
    m = p.monitor(p.channel('CA:SCANNED'))
    p.next_update(m)
    check(updates_within(lambda t: p.next_update(m, t), 1.0) >= 5, 'PVA: scanned record updates')

    const = c.subscribe(c.connect('CA:SCAN_CONST'), ca.DBR_DOUBLE, 1, ca.DBE_VALUE | ca.DBE_ALARM)
    c.next_event(const)
    time.sleep(0.3)
    c.echo()
    c.events = [e for e in c.events if e[0][5] != const]
    check(updates_within(lambda t: c.next_event(const, t), 1.0) == 0, 'CA: constant scanned record is silent (MDEL 0)')
    pm = p.monitor(p.channel('CA:SCAN_CONST'))
    p.next_update(pm)
    check(updates_within(lambda t: p.next_update(pm, t), 1.0) == 0,
          'PVA: constant scanned record is silent (MDEL 0, as QSRV)')
    c.close()
    p.close()


def test_pva_only_records():
    """Structure records are served by PVA and not by CA."""
    p = pv.PVAClient('127.0.0.1', PVA_TCP)
    v = p.get(p.channel('XP:STRUCT'))
    check(isinstance(v, dict), 'PVA serves the structure record XP:STRUCT')
    p.close()
    c = ca.CAClient('127.0.0.1', CA_PORT, timeout=0.9)
    check(c.search('XP:STRUCT') is None, 'CA does not answer a search for the structure record')
    check(c.search('XP:STRUCT', reply=ca.DO_REPLY) == 'NOT_FOUND', 'CA: NOT_FOUND when a reply is asked for')


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    server, dbd = sys.argv[1], sys.argv[2]
    env = dict(os.environ, EPICS_CA_SERVER_PORT=str(CA_PORT), EPICS_CA_REPEATER_PORT='17065',
               EPICS_CAS_BEACON_ADDR_LIST='127.0.0.1',
               EPICS_PVA_SERVER_PORT=str(PVA_TCP), EPICS_PVA_BROADCAST_PORT=str(PVA_UDP))
    # The IOC's output goes to a file: an unread pipe fills up and blocks the
    # IOC's logging, which freezes the IOC.
    log_file = tempfile.TemporaryFile()
    # ca_e2e.db (CA-compatible records) plus the PVA-only records.
    db = tempfile.NamedTemporaryFile('w', suffix='.db', delete=False)
    for part in ('ca_e2e.db', 'capva_pva_only.db', 'group_llrf.db'):
        with open(os.path.join(HERE, 'db', part)) as f:
            db.write(f.read() + '\n')
    db.close()
    proc = subprocess.Popen([server, db.name, dbd], env=env,
                            stdin=subprocess.PIPE, stdout=log_file, stderr=subprocess.STDOUT)
    try:
        time.sleep(1.0)
        # 1. The CA suite against the combined IOC (needs the fresh database).
        r = subprocess.run([sys.executable, os.path.join(HERE, 'ca_e2e_test.py'),
                            '--target', '127.0.0.1:%d' % CA_PORT],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
        out = r.stdout.decode(errors='replace')
        check(r.returncode == 0, 'CA suite against the combined IOC:\n' + out[-2000:])
        # 2. Cross-protocol.
        for t in (test_pva_reads_shared_records, test_cross_puts, test_strings_both, test_mbb_both,
                  test_links_both, test_alarm_status_both, test_groups,
                  test_scanner_both,
                  test_pva_only_records):
            try:
                t()
            except Exception as e:  # noqa: BLE001
                check(False, '%s raised %r' % (t.__name__, e))
    finally:
        proc.stdin.close()      # the IOC shell's stdin: lets its thread end
        proc.terminate()
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            check(False, 'combined IOC did not stop within 10 s of SIGTERM')
        os.unlink(db.name)
    check(proc.returncode == 0, 'combined IOC exit code %r' % proc.returncode)
    if failures:
        log_file.seek(0)
        print(log_file.read().decode(errors='replace')[-3000:])
        print('CAPVAEndToEndTest: FAIL (%d)' % len(failures))
        return 1
    print('CAPVAEndToEndTest: PASS (CA suite on the combined IOC, PVA reads, '
          'CA<->PVA puts and monitors, scanner on both, MDEL on both, PVA-only records, group PVs)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
