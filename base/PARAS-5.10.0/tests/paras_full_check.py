#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""Load tests/db/paras_full_check.db on a PARAS IOC and check every record.

    python3 tests/paras_full_check.py [BUILD_DIR] [--ca-only]   (default build/LINUX)
    make test-full-db

Starts its own IOC (CAPVAServerDemo with CA and PVA), reads every record
and the supported fields over CA and PVA with the PARAS client tools,
exercises writes, links and scanning, prints one line per check and exits 0
when all pass.

CA-only image (--ca-only, or automatic when the build has CAServerDemo but no
CAPVAServerDemo): the IOC skips the PVA-only records (ndarray, structure,
structureArray; group PVs are PVA too), every other record is checked over
CA, and the PVA-only checks are reported as skipped. Its IOC uses private ports (25064/25065 CA, 25075/25076 PVA;
PARAS_CHECK_PORT_BASE moves them), so other IOCs on the machine may keep
running.
"""
import json
import os
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ARGS = [a for a in sys.argv[1:] if not a.startswith('--')]
BUILD = ARGS[0] if ARGS else os.path.join(ROOT, 'build', 'LINUX')
CA_ONLY = '--ca-only' in sys.argv or (
    not os.access(os.path.join(BUILD, 'CAPVAServerDemo'), os.X_OK) and
    os.access(os.path.join(BUILD, 'CAServerDemo'), os.X_OK))
IOC = 'CAServerDemo' if CA_ONLY else 'CAPVAServerDemo'
DB = os.path.join(ROOT, 'tests', 'db', 'paras_full_check.db')
# Private ports (PARAS_CHECK_PORT_BASE, default 25064): the checker's IOC and
# tools never meet another IOC on this machine, whatever ports it uses.
BASE = int(os.environ.get('PARAS_CHECK_PORT_BASE', '25064'))
ENV = dict(os.environ,
           EPICS_CA_SERVER_PORT=str(BASE), EPICS_CA_REPEATER_PORT=str(BASE + 1),
           EPICS_PVA_SERVER_PORT=str(BASE + 11), EPICS_PVA_BROADCAST_PORT=str(BASE + 12),
           EPICS_CA_ADDR_LIST='127.0.0.1', EPICS_CA_AUTO_ADDR_LIST='NO',
           EPICS_PVA_ADDR_LIST='127.0.0.1', EPICS_PVA_AUTO_ADDR_LIST='NO')

results = []
skipped = []


def tool(name, *args):
    p = subprocess.run([os.path.join(BUILD, name)] + [str(a) for a in args],
                       capture_output=True, text=True, timeout=20, env=ENV)
    return p.stdout.strip()


def ca(pv):
    return tool('paras-caget', '-t', pv)


def pva(pv):
    out = tool('paras-pvget', '-j', pv)
    return json.loads(out.split(' ', 1)[1]) if ' ' in out else None


def put(pv, *values):
    tool('paras-caput', '-t', pv, *values)


def check(name, got, want):
    ok = got == want
    if not ok and isinstance(want, float):
        try:
            ok = abs(float(got) - want) < 1e-6
        except (TypeError, ValueError):
            ok = False
    results.append(ok)
    print(('PASS ' if ok else 'FAIL ') + name + ('' if ok else f'   got {got!r}, want {want!r}'))


IOC_PROC = None


def post_event(name):
    """Post an event through the IOC shell (stdin), as an operator would."""
    IOC_PROC.stdin.write(f'postEvent {name}\n')
    IOC_PROC.stdin.flush()
    time.sleep(0.4)


def pvacheck(name, got, want):
    """A check that needs PVA: `got` is a function, called only when the IOC serves PVA."""
    if CA_ONLY:
        skipped.append(name)
        print('SKIP ' + name + '   (PVA only)')
        return
    check(name, got(), want)


def main():
    tools = (IOC, 'paras-caget', 'paras-caput') + (() if CA_ONLY else ('paras-pvget', 'paras-pvput'))
    for t in tools:
        if not os.access(os.path.join(BUILD, t), os.X_OK):
            print(f'missing {BUILD}/{t}: build PARAS (and the client tools) first')
            return 2
    print('IOC:', IOC, '(CA only: PVA-only records and checks skipped)' if CA_ONLY else '(CA and PVA)')
    ioc = subprocess.Popen([os.path.join(BUILD, IOC), DB,
                            os.path.join(BUILD, 'parasSupport.dbd')],
                           stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           text=True, env=ENV)
    global IOC_PROC
    IOC_PROC = ioc
    try:
        for _ in range(50):
            if ca('PT:AI') == '12.5':
                break
            if ioc.poll() is not None:
                print('IOC exited:\n' + ioc.stdout.read())
                return 1
            time.sleep(0.2)
        run_checks()
    finally:
        ioc.stdin.close()
        ioc.terminate()
        ioc.wait(timeout=5)
    failed = results.count(False)
    print(f'\nparas_full_check: {len(results) - failed}/{len(results)} checks passed'
          + (f', {len(skipped)} PVA-only skipped (CA-only IOC)' if skipped else ''))
    return 0 if failed == 0 else 1


def run_checks():
    # ai: value, units, precision, display limits, alarm limits and severities
    check('ai VAL from INP constant (PINI)', ca('PT:AI'), '12.5')
    for f, v in (('EGU', 'mA'), ('PREC', '3'), ('HOPR', '100'), ('LOPR', '-100'), ('HIHI', '90'),
                 ('HIGH', '50'), ('LOW', '-50'), ('LOLO', '-90'), ('HHSV', 'MAJOR'), ('HSV', 'MINOR'),
                 ('LSV', 'MINOR'), ('LLSV', 'MAJOR'), ('HYST', '1'), ('DTYP', 'Soft Channel')):
        check(f'ai .{f}', ca('PT:AI.' + f), v)
    pvacheck('ai PVA display.limitHigh/Low',
             lambda: (lambda d: (d['display']['limitHigh'], d['display']['limitLow']))(pva('PT:AI')), (100, -100))
    pvacheck('ai PVA control = display limits',
             lambda: (lambda d: (d['control']['limitHigh'], d['control']['limitLow']))(pva('PT:AI')), (100, -100))
    pvacheck('ai PVA valueAlarm.highAlarmLimit', lambda: pva('PT:AI')['valueAlarm']['highAlarmLimit'], 90)
    pvacheck('ai PVA units/precision',
             lambda: (lambda d: (d['display']['units'], d['display']['precision']))(pva('PT:AI')), ('mA', 3))
    check('ai in HIGH alarm at start: SEVR', ca('PT:AI:ALARM.SEVR'), 'MINOR')
    check('ai in HIGH alarm at start: STAT', ca('PT:AI:ALARM.STAT'), 'HIGH')
    check('ai Test Channel DTYP', (ca('PT:AI:TESTCH'), ca('PT:AI:TESTCH.DTYP')), ('7', 'Test Channel'))
    check('ai Raw Soft: RVAL 100 SLOPE -> 52', (ca('PT:AI:RAW.RVAL'), ca('PT:AI:RAW')), ('100', '52'))

    # ao: drive limits, raw conversion, closed loop, links
    check('ao .DRVH/.DRVL', (ca('PT:AO.DRVH'), ca('PT:AO.DRVL')), ('20', '-20'))
    pvacheck('ao PVA control = DRVL/DRVH',
             lambda: (lambda d: (d['control']['limitLow'], d['control']['limitHigh']))(pva('PT:AO')), (-20, 20))
    pvacheck('ao PVA display = LOPR/HOPR',
             lambda: (lambda d: (d['display']['limitLow'], d['display']['limitHigh']))(pva('PT:AO')), (-25, 25))
    check('ao OUT PP -> longout (PINI)', ca('PT:LO:SINK'), '5')
    check('ai CP link follows ao', ca('PT:AI:CP'), '5')
    check('ao FLNK -> calc A*B+C', ca('PT:CALC'), '11')
    check('ao closed_loop DOL from calc', ca('PT:AO:DOL'), '11')
    check('ao Raw Soft OUT carries RVAL at start (52 -> 100)', ca('PT:LI:RAWSINK'), '100')
    put('PT:AO', 30)
    check('ao write clamped to DRVH', ca('PT:AO'), '20')
    check('ao HIHI 18 -> MAJOR', ca('PT:AO.SEVR'), 'MAJOR')
    check('MS link carries MAJOR to PT:AI:CP', (ca('PT:AI:CP'), ca('PT:AI:CP.SEVR')), ('20', 'MAJOR'))
    check('calc follows (2*20+1)', ca('PT:CALC'), '41')
    put('PT:AO', 5)
    check('alarm clears below HIHI', ca('PT:AO.SEVR'), 'NO_ALARM')
    put('PT:AO:RAW', 12)
    check('ao Raw Soft write: VAL 12 -> RVAL 20 at OUT', ca('PT:LI:RAWSINK'), '20')

    # longin / longout
    for f, v in (('HOPR', '1000'), ('LOPR', '0'), ('HIHI', '900'), ('LOLO', '5'), ('EGU', 'counts')):
        check(f'longin .{f}', ca('PT:LI.' + f), v)
    pvacheck('longin PVA display limits',
             lambda: (lambda d: (d['display']['limitLow'], d['display']['limitHigh']))(pva('PT:LI')), (0, 1000))
    check('longout OUT -> longin (PINI)', ca('PT:LI:COPY'), '7')
    put('PT:LO', 150)
    check('longout write clamped to DRVH 100', ca('PT:LO'), '100')
    check('longout HIGH 90 -> MINOR', ca('PT:LO.SEVR'), 'MINOR')
    put('PT:LI', 950)
    check('longin HIHI 900 -> MAJOR / HIHI', (ca('PT:LI.SEVR'), ca('PT:LI.STAT')), ('MAJOR', 'HIHI'))
    put('PT:LI', 7)
    check('longin LOW 10 -> MINOR', ca('PT:LI.SEVR'), 'MINOR')
    check('calcout On Change: 7 -> 100 keeps A>3 = 1, no new output', (ca('PT:CALCOUT'), ca('PT:LI:CALCOUTSINK')),
          ('1', '70'))
    put('PT:LO', 2)
    check('calcout VAL 0 after change, OUT 20', (ca('PT:CALCOUT'), ca('PT:LI:CALCOUTSINK')), ('0', '20'))

    # bi / bo
    check('bi ZNAM/ONAM state', (ca('PT:BI'), ca('PT:BI.ZNAM'), ca('PT:BI.ONAM')), ('Open', 'Closed', 'Open'))
    put('PT:BO', 'Enabled')
    check('bo by state name, OUT -> longin', (ca('PT:BO'), ca('PT:LI:BOCOPY')), ('Enabled', '1'))
    check('bi is read-only (put refused)', 'refused' in tool('paras-caput', 'PT:BI', 0), True)
    pvacheck('bo PVA enum choices', lambda: pva('PT:BO')['value']['choices'], ['Disabled', 'Enabled'])

    # mbbi / mbbo
    check('mbbi state 2 "Two", TWSV MINOR', (ca('PT:MBBI'), ca('PT:MBBI.SEVR')), ('Two', 'MINOR'))
    pvacheck('mbbi 16 choices', lambda: (lambda c: (len(c), c[15]))(pva('PT:MBBI')['value']['choices']),
             (16, 'Fifteen'))
    put('PT:MBBI', 3)
    check('mbbi THSV MAJOR', ca('PT:MBBI.SEVR'), 'MAJOR')
    check('mbbi Raw: 0x50, NOBT 4, SHFT 4 -> "Five"', (ca('PT:MBBI:RAW.RVAL'), ca('PT:MBBI:RAW')), ('80', 'Five'))
    check('mbbo OUT -> longin (PINI)', ca('PT:LI:MBBOCOPY'), '1')
    put('PT:MBBO', 'Fault')
    check('mbbo TWSV MAJOR', ca('PT:MBBO.SEVR'), 'MAJOR')
    check('mbbo Raw: state value 3 << SHFT 2 = 12', ca('PT:LI:MBBORAWCOPY'), '12')

    # mbbiDirect / mbboDirect
    check('mbbiDirect value and bits', (ca('PT:MBBID'), ca('PT:MBBID.B0'), ca('PT:MBBID.B1'), ca('PT:MBBID.B2')),
          ('5', '1', '0', '1'))
    check('mbbiDirect Raw: 0x14 >> 2 = 5', ca('PT:MBBID:RAW'), '5')
    check('mbboDirect OUT -> longin', ca('PT:LI:MBBODCOPY'), '9')
    check('mbboDirect Raw: 9 << 1 = 18', ca('PT:LI:MBBODRAWCOPY'), '18')
    put('PT:MBBOD.B1', 1)
    check('mbboDirect bit write B1 -> 11', (ca('PT:MBBOD'), ca('PT:LI:MBBODCOPY')), ('11', '11'))

    # strings
    check('stringin VAL', ca('PT:SI'), 'hello PARAS')
    check('stringout OUT -> stringin', ca('PT:SI:COPY'), 'linac30')
    put('PT:SO', 'beam on')
    check('stringout write with a space', ca('PT:SI:COPY'), 'beam on')

    # waveform
    for f, v in (('NELM', '16'), ('EGU', 'mm'), ('PREC', '2'), ('HOPR', '10'), ('LOPR', '-10')):
        check(f'waveform .{f}', ca('PT:WF.' + f), v)
    pvacheck('waveform PVA display limits',
             lambda: (lambda d: (d['display']['limitLow'], d['display']['limitHigh']))(pva('PT:WF')), (-10, 10))
    put('PT:WF', 1.5, 2.5, 3.5)
    check('waveform write over CA, NORD', (ca('PT:WF'), ca('PT:WF.NORD')), ('3 1.5 2.5 3.5', '3'))
    pvacheck('waveform read over PVA', lambda: pva('PT:WF')['value'], [1.5, 2.5, 3.5])
    put('PT:WF:BIG', *range(2048))
    check('waveform 2048 points over CA', ca('PT:WF:BIG.NORD'), '2048')
    pvacheck('waveform 2048 points over PVA', lambda: len(pva('PT:WF:BIG')['value']), 2048)

    # calc family
    check('calc functions NINT(ABS(-2.6))+MAX(SQRT(16),PI) = 7', ca('PT:CALC:MATH'), '7')
    a = int(ca('PT:CALC:COUNT')); time.sleep(2.2); b = int(ca('PT:CALC:COUNT'))
    check('calc SCAN 1 second counts', (b - a) % 100 in (2, 3), True)
    # SCAN "Event": nothing processes until the event is posted
    check('Event records idle before any event', (ca('PT:EVT:COUNT'), ca('PT:EVT:BEAM_ON')), ('0', '0'))
    put('PT:AO', 6)
    post_event('10')
    check('postEvent 10 processes both listeners', (ca('PT:EVT:COUNT'), ca('PT:EVT:SAMPLE')), ('1', '6'))
    check('event 10 leaves BEAM_ON listener alone', ca('PT:EVT:BEAM_ON'), '0')
    post_event('BEAM_ON')
    post_event('BEAM_ON')
    check('named event BEAM_ON processes its listener twice', (ca('PT:EVT:BEAM_ON'), ca('PT:EVT:COUNT')), ('2', '1'))
    put('PT:AO', 5)
    put('PT:FANOUT.PROC', 1)
    check('fanout processes LNK0 and LNK1', (ca('PT:FO:C0'), ca('PT:FO:C1')), ('1', '1'))
    put('PT:DFANOUT', 3.25)
    check('dfanout writes OUTA and OUTB', (ca('PT:DF:A'), ca('PT:DF:B')), ('3.25', '3.25'))
    put('PT:SEQ.PROC', 1)
    time.sleep(0.5)
    check('seq writes DO0/DO1 to LNK0/LNK1', (ca('PT:SEQ:A'), ca('PT:SEQ:B')), ('3', '4'))

    if CA_ONLY:
        for name in ('NTNDArray dims/elements (4 records)', 'Simulation uniqueId advances',
                     'Simulation attribute SimFrame', 'Soft Channel ndarray', 'structure typed fields',
                     'structureArray fixed schema', 'group PV members'):
            pvacheck(name, None, None)
        absent = [pv for pv in ('PT:CAM:SIM:U16', 'PT:STRUCT')
                  if 'not connected' in tool('paras-caget', '-t', '-w', '1', pv)]
        check('PVA-only records skipped by the CA-only IOC', len(absent), 2)
        return
    # NTNDArray
    for pv, dims, n in (('PT:CAM:SIM:U16', [64, 48], 3072), ('PT:CAM:SIM:U8', [32, 32], 1024),
                        ('PT:CAM:SIM:F64', [256], 256), ('PT:CAM:SIM:I32', [16, 16, 3], 768)):
        d = pva(pv)
        check(f'{pv} NTNDArray dims/elements', ([x['size'] for x in d['dimension']], len(d['value'])), (dims, n))
    u1 = pva('PT:CAM:SIM:U8')['uniqueId']; time.sleep(1.2); u2 = pva('PT:CAM:SIM:U8')['uniqueId']
    check('Simulation uniqueId advances (.5 second)', u2 - u1 >= 2, True)
    d = pva('PT:CAM:SIM:U16')
    check('Simulation attribute SimFrame', d['attribute'][0]['name'], 'SimFrame')
    d = pva('PT:CAM:SOFT')
    check('Soft Channel ndarray starts as zeros 8x4',
          ([x['size'] for x in d['dimension']], len(d['value']), max(d['value'])), ([8, 4], 32, 0))

    # structures and group
    d = pva('PT:STRUCT')
    check('structure typed fields',
          (d['measurement']['power'], d['measurement']['total'], d['status']['locked'], d['status']['mode'],
           d['trace'], d['labels'], d['bpm'][1]['y']),
          (1.5, 12345678901, True, 'auto', [1, 2, 3], ['a,b', 'c'], -0.4))
    d = pva('PT:STRUCTARRAY')
    check('structureArray fixed schema', (len(d['positions']), d['positions'][1]['z']), (2, 30))
    put('PT:AO', 7)
    d = pva('PT:GROUP')
    check('group PV members', (d['readback']['value'], d['readback']['display']['units'],
                               d['enable']['choices'][d['enable']['index']]), (7, 'A', 'On'))


if __name__ == '__main__':
    sys.exit(main())
