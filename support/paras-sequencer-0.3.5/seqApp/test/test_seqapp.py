#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
seqApp end to end: two cavity machines (seq/cav.json, R=M1R1: and M1R2:)
against a PARAS soft IOC that stands in for the LLRF board, over pvAccess.

    make test        (TOP, BIN and PARAS from the build)

Covered:
  Start        seqLoad before iocInit makes the machines and their records;
               both reach OFF once their PVs connect; TYPE, DISC, ENABLE, CMDS
  Refusals     a command the state does not accept fails the put with the
               reason ("lock not allowed in OFF"); MSG says it; nothing changes
  Commands     rfon -> SEL, entry puts reach the board (RUN, AMP_SP); CMDS and
               TRANS follow; calc "mode == 1 ? 0.2 : 0.1" computes the set point
  Guards       trip -> FAULT (MAJOR/STATE alarm, RUN off, only reset allowed);
               "trip || !locked" held 500 ms: a short dip does nothing, a long
               one goes to FAULT
  Enable       ENABLE 0: MINOR/DISABLE, commands refused, guards ignored;
               ENABLE 1: guards checked again at once
  Independence the second machine is untouched by the first one's commands
  Disconnect   the board IOC stops: both machines go to FAULT (on_disconnect),
               DISC counts the PVs; it comes back: DISC 0, reset to OFF
  Shell        seqShow, seqShow <machine>, seqLog after iocInit in st.cmd
  Load errors  a duplicate machine and a definition with an error stop the
               start-up script with the loader's message
Ports: PSEQ_TEST_PORT_BASE (default 21700, below the ephemeral range).
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

# Paths: the TOP and its bin/, and PARAS base for the soft IOC and the
# command-line tools (paras-pvget, paras-pvput). The build passes them in
# the environment; the defaults work when run from the package.
HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.environ.get('TOP') or os.path.dirname(os.path.dirname(HERE))
PARAS = os.environ['PARAS'] if os.environ.get('PARAS') else None
BIN = os.environ.get('BIN') or os.path.join(TOP, 'bin', 'LINUX')
SEQAPP = os.path.join(BIN, 'seqApp')
if PARAS is None:
    for line in open(os.path.join(TOP, 'configure', 'RELEASE')):
        if line.startswith('PARAS ='):
            PARAS = line.split('=', 1)[1].strip()
PARAS_BIN = os.path.join(PARAS, 'bin', 'LINUX')
SOFTIOC = os.path.join(PARAS_BIN, 'paras-ioc')
PVGET = os.path.join(PARAS_BIN, 'paras-pvget')
PVPUT = os.path.join(PARAS_BIN, 'paras-pvput')
sys.path.insert(0, os.path.join(PARAS, 'tools'))
import pva_client as pv  # noqa: E402
# Each IOC gets its own pvAccess ports, so the test can run next to other
# IOCs on the same computer without them seeing each other's PVs.
BASE = int(os.environ.get('PSEQ_TEST_PORT_BASE', '21700'))
BOARD, SEQ = BASE, BASE + 10            # PVA TCP ports; UDP search port = TCP + 1
WORK = tempfile.mkdtemp(prefix='pseq-')
failures, checks = [], [0]

# The stand-in for the LLRF board: one record per PV of seq/cav.json,
# loaded twice with R=M1R1: and R=M1R2:. PINI so they start defined.
BOARD_DB = '''
record(bo, "$(R)LLRF:RUN")       { field(PINI, "YES") field(ZNAM, "Off") field(ONAM, "On") }
record(bo, "$(R)LLRF:LOCK")      { field(PINI, "YES") field(ZNAM, "Off") field(ONAM, "On") }
record(bo, "$(R)LLRF:LOCKED")    { field(PINI, "YES") field(ZNAM, "No")  field(ONAM, "Yes") }
record(bo, "$(R)LLRF:TRIP")      { field(PINI, "YES") field(ZNAM, "OK")  field(ONAM, "Trip") }
record(longout, "$(R)LLRF:MODE") { field(PINI, "YES") }
record(ao, "$(R)LLRF:AMP_SP")    { field(PINI, "YES") field(PREC, "3") }
'''


def check(cond, what):
    checks[0] += 1
    if not cond:
        failures.append(what)
        print('FAIL:', what)
    return cond


# A program run in the background with its output in a log file in WORK;
# stop() ends it politely, then forcefully.
class Proc:
    def __init__(self, tag, args, env):
        self.log = os.path.join(WORK, tag + '.log')
        self.args, self.env = args, env
        self.p = None
        self.start()

    def start(self):
        self.f = open(self.log, 'a')
        self.p = subprocess.Popen(self.args, stdin=subprocess.DEVNULL, stdout=self.f, stderr=subprocess.STDOUT,
                                  env=self.env, cwd=WORK)

    def stop(self):
        if self.p and self.p.poll() is None:
            self.p.terminate()
            try:
                self.p.wait(5)
            except subprocess.TimeoutExpired:
                self.p.kill()
                self.p.wait()
        self.f.close()

    def text(self):
        with open(self.log) as f:
            return f.read()


# Environment for one IOC: its own server ports and, with search, where
# to look for the other IOC's PVs (no broadcast to the whole network).
def server_env(port, search=None):
    env = dict(os.environ, EPICS_PVA_SERVER_PORT=str(port), EPICS_PVA_BROADCAST_PORT=str(port + 1))
    if search:
        env.update(EPICS_PVA_ADDR_LIST='127.0.0.1:%d' % (search + 1), EPICS_PVA_AUTO_ADDR_LIST='NO')
    return env


def tool(args, port):
    env = dict(os.environ, EPICS_PVA_ADDR_LIST='127.0.0.1:%d' % (port + 1), EPICS_PVA_AUTO_ADDR_LIST='NO')
    r = subprocess.run(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True,
                       timeout=30)
    return r.returncode, r.stdout


def get(name, port=SEQ):
    rc, out = tool([PVGET, '-w', '3', '-j', name], port)
    try:
        return json.loads(out.split(None, 1)[1])
    except (IndexError, ValueError):
        return None


def value(name, port=SEQ):
    d = get(name, port)
    if d is None:
        return None
    v = d.get('value')
    return v.get('index') if isinstance(v, dict) else v


def put(name, v, port=SEQ):
    return tool([PVPUT, name, str(v)], port)


# Things happen asynchronously (a put, then the machine reacts, then the
# records update): poll fn until it is true or the time is up, instead of
# sleeping a fixed time.
def wait_for(fn, timeout=5.0):
    end = time.time() + timeout
    while time.time() < end:
        r = fn()
        if r:
            return r
        time.sleep(0.05)
    return fn()


def stamp(name, port):
    """The PV's time stamp (POSIX seconds) as the server set it."""
    d = get(name, port)
    t = d['timeStamp']
    return t['secondsPastEpoch'] + t['nanoseconds'] * 1e-9


def since(r):
    """SINCE (local time with ms) as POSIX seconds."""
    text = value('RM:CAV:%sSINCE' % r)
    whole, ms = text.rsplit('.', 1)
    return time.mktime(time.strptime(whole, '%Y-%m-%d %H:%M:%S')) + int(ms) / 1000.0


def state(r):
    return value('RM:CAV:%sSTATE' % r)


def alarm(r):
    d = get('RM:CAV:%sSTATE' % r)
    return (d['alarm']['severity'], d['alarm']['message']) if d else None


def write_st(name, body):
    path = os.path.join(WORK, name)
    with open(path, 'w') as f:
        f.write('epicsEnvSet("TOP", "%s")\n' % TOP + body)
    return path


def main():
    for p in (SEQAPP, SOFTIOC, PVGET, PVPUT):
        if not os.path.exists(p):
            print('test_seqapp: missing %s' % p)
            return 1
    db = os.path.join(WORK, 'board.db')
    with open(db, 'w') as f:
        f.write(BOARD_DB)
    board_args = [SOFTIOC, '--no-shell', '-m', 'R=M1R1:', db, '-m', 'R=M1R2:', db]
    # The board IOC first, then seqApp with a start-up script that loads two
    # machines from the same file with different macros, as a real site does.
    board = Proc('board', board_args, server_env(BOARD))
    st = write_st('st.cmd', '''seqLoad("$(TOP)/seq/cav.json", "SEQ=RM:,R=M1R1:")
seqLoad("$(TOP)/seq/cav.json", "SEQ=RM:,R=M1R2:")
iocInit()
seqShow
seqShow cav-M1R1:
seqLog cav-M1R1: 5
''')
    seq = Proc('seq', [SEQAPP, '--no-shell', st], server_env(SEQ, search=BOARD))
    try:
        run(board, seq)
    finally:
        seq.stop()
        board.stop()
    load_errors()
    if failures:
        print('test_seqapp: FAIL (%d of %d checks); logs in %s' % (len(failures), checks[0], WORK))
        return 1
    shutil.rmtree(WORK, ignore_errors=True)
    print('test_seqapp: PASS (%d checks: start, refusals, commands, calc, guards, held, enable, '
          'independence, disconnect, shell, load errors)' % checks[0])
    return 0


def run(board, seq):
    # ---- Start ----------------------------------------------------------------
    check(wait_for(lambda: state('M1R1:') == 'OFF' and state('M1R2:') == 'OFF', 10), 'both machines reach OFF')
    check(value('RM:CAV:M1R1:CMDS') == ['rfon'], 'OFF allows rfon only: %s' % value('RM:CAV:M1R1:CMDS'))
    check(str(value('RM:CAV:M1R1:TYPE')).startswith('json ') and
          str(value('RM:CAV:M1R1:TYPE')).endswith('seq/cav.json'), 'TYPE: %s' % value('RM:CAV:M1R1:TYPE'))
    check(value('RM:CAV:M1R1:DISC') == 0, 'DISC 0 once connected')
    check(value('RM:CAV:M1R1:ENABLE') == 1, 'ENABLE: Enabled')
    check(alarm('M1R1:') == (0, 'NO_ALARM'), 'OFF: no alarm: %s' % (alarm('M1R1:'),))
    t0 = value('RM:CAV:M1R1:TRANS')

    # ---- Refusals ---------------------------------------------------------------
    rc, out = put('RM:CAV:M1R1:CMD', 'lock')
    check(rc != 0 and 'lock not allowed in OFF' in out, 'refused put carries the reason: %r' % out.strip())
    check(value('RM:CAV:M1R1:MSG') == 'lock not allowed in OFF', 'MSG: %s' % value('RM:CAV:M1R1:MSG'))
    rc, out = put('RM:CAV:M1R1:CMD', 'fly')
    check(rc != 0 and "has no command 'fly'" in out, 'unknown command refused: %r' % out.strip())
    check(state('M1R1:') == 'OFF', 'refusals change nothing')

    # ---- Commands, entry puts, calc ------------------------------------------------
    rc, out = put('RM:CAV:M1R1:CMD', 'rfon')
    check(rc == 0, 'rfon accepted: %r' % out.strip())
    check(wait_for(lambda: state('M1R1:') == 'SEL'), 'rfon -> SEL')
    check(wait_for(lambda: value('M1R1:LLRF:RUN', BOARD) == 1), 'entry put RUN=1 reached the board')
    check(abs((value('M1R1:LLRF:AMP_SP', BOARD) or 0) - 0.1) < 1e-9, 'calc: mode 0 -> AMP_SP 0.1')
    check(value('RM:CAV:M1R1:CMDS') == ['lock', 'rfoff'], 'SEL allows lock, rfoff: %s' % value('RM:CAV:M1R1:CMDS'))
    check(value('RM:CAV:M1R1:TRANS') == t0 + 1, 'TRANS counts the transition')
    check(len(str(value('RM:CAV:M1R1:SINCE'))) >= 19, 'SINCE: %s' % value('RM:CAV:M1R1:SINCE'))
    put('M1R1:LLRF:MODE', 1, BOARD)
    put('RM:CAV:M1R1:CMD', 'rfoff')
    wait_for(lambda: state('M1R1:') == 'OFF')
    put('RM:CAV:M1R1:CMD', 'rfon')
    check(wait_for(lambda: abs((value('M1R1:LLRF:AMP_SP', BOARD) or 0) - 0.2) < 1e-9),
          'calc ?: : mode 1 -> AMP_SP 0.2')

    # ---- Guards: trip -> FAULT ---------------------------------------------------------
    put('M1R1:LLRF:TRIP', 1, BOARD)
    check(wait_for(lambda: state('M1R1:') == 'FAULT'), 'trip -> FAULT')
    check(wait_for(lambda: value('M1R1:LLRF:RUN', BOARD) == 0), 'FAULT entry put RUN=0')
    a = alarm('M1R1:')
    check(a is not None and a[0] == 2 and 'STATE' in a[1], 'FAULT: MAJOR/STATE alarm: %s' % (a,))
    check(value('RM:CAV:M1R1:CMDS') == ['reset'], 'FAULT allows reset only')
    put('M1R1:LLRF:TRIP', 0, BOARD)
    put('RM:CAV:M1R1:CMD', 'reset')
    check(wait_for(lambda: state('M1R1:') == 'OFF'), 'reset -> OFF')
    check(wait_for(lambda: alarm('M1R1:') == (0, 'NO_ALARM')), 'alarm cleared in OFF: %s' % (alarm('M1R1:'),))

    # ---- held: "trip || !locked" for 500 ms ----------------------------------------------
    put('M1R1:LLRF:LOCKED', 1, BOARD)
    put('RM:CAV:M1R1:CMD', 'rfon')
    wait_for(lambda: state('M1R1:') == 'SEL')
    put('RM:CAV:M1R1:CMD', 'lock')
    check(wait_for(lambda: state('M1R1:') == 'LOCKED'), 'lock -> LOCKED')
    check(wait_for(lambda: value('M1R1:LLRF:LOCK', BOARD) == 1), 'entry put LOCK=1')
    # The dip goes over one direct pvAccess connection (the client tools
    # take a few hundred ms each to start and search).
    c = pv.PVAClient(port=BOARD)
    sid = c.channel('M1R1:LLRF:LOCKED')
    c.put_path(sid, 'value.index', 0, 'i')
    t_down = stamp('M1R1:LLRF:LOCKED', BOARD)
    c.put_path(sid, 'value.index', 1, 'i')          # a dip shorter than 500 ms
    c.close()
    dip = stamp('M1R1:LLRF:LOCKED', BOARD) - t_down
    time.sleep(0.8)
    if dip < 0.45:
        check(state('M1R1:') == 'LOCKED', 'a %.0f ms unlock does not trip the 500 ms held guard' % (dip * 1000))
    else:
        print('note: the dip took %.0f ms (slow host): short-dip check skipped' % (dip * 1000))
    put('M1R1:LLRF:LOCKED', 0, BOARD)
    t_down = stamp('M1R1:LLRF:LOCKED', BOARD)
    check(wait_for(lambda: state('M1R1:') == 'FAULT', 3), 'unlocked for 500 ms -> FAULT')
    held = since('M1R1:') - t_down
    check(0.5 <= held < 0.9, 'FAULT %.0f ms after the unlock (held 500 ms, tick 10 ms)' % (held * 1000))
    put('M1R1:LLRF:LOCKED', 1, BOARD)
    put('RM:CAV:M1R1:CMD', 'reset')
    wait_for(lambda: state('M1R1:') == 'OFF')

    # ---- Enable -----------------------------------------------------------------------
    put('RM:CAV:M1R1:CMD', 'rfon')
    wait_for(lambda: state('M1R1:') == 'SEL')
    rc, out = put('RM:CAV:M1R1:ENABLE', 0)
    check(rc == 0 and wait_for(lambda: value('RM:CAV:M1R1:ENABLE') == 0), 'ENABLE 0 disables')
    a = wait_for(lambda: alarm('M1R1:') if alarm('M1R1:') and alarm('M1R1:')[0] == 1 else None)
    check(a is not None and 'DISABLE' in a[1], 'disabled: MINOR/DISABLE: %s' % (a,))
    check(wait_for(lambda: value('RM:CAV:M1R1:CMDS') == []), 'disabled: no commands allowed')
    rc, out = put('RM:CAV:M1R1:CMD', 'rfoff')
    check(rc != 0 and 'cav-M1R1: is disabled' in out, 'disabled: command refused: %r' % out.strip())
    put('M1R1:LLRF:TRIP', 1, BOARD)
    time.sleep(0.3)
    check(state('M1R1:') == 'SEL', 'disabled: the trip guard is not acted on')
    put('RM:CAV:M1R1:ENABLE', 1)
    check(wait_for(lambda: state('M1R1:') == 'FAULT'), 'enabled again: the guard is checked at once -> FAULT')
    put('M1R1:LLRF:TRIP', 0, BOARD)
    put('RM:CAV:M1R1:CMD', 'reset')
    wait_for(lambda: state('M1R1:') == 'OFF')

    # ---- Independence ------------------------------------------------------------------
    check(state('M1R2:') == 'OFF' and value('M1R2:LLRF:RUN', BOARD) == 0 and value('RM:CAV:M1R2:TRANS') == 1,
          'M1R2 untouched by M1R1')

    # ---- Disconnect -------------------------------------------------------------------
    board.stop()
    check(wait_for(lambda: state('M1R1:') == 'FAULT' and state('M1R2:') == 'FAULT', 10),
          'board IOC gone: both machines -> FAULT (on_disconnect)')
    check(wait_for(lambda: value('RM:CAV:M1R1:DISC') == 6, 5), 'DISC counts the 6 PVs: %s'
          % value('RM:CAV:M1R1:DISC'))
    check('disconnected' in str(value('RM:CAV:M1R2:MSG')), 'MSG keeps the cause, the disconnect: %s'
          % value('RM:CAV:M1R2:MSG'))
    check(value('RM:CAV:M1R2:TRANS') == 2, 'one transition to FAULT, no retry loop: TRANS %s'
          % value('RM:CAV:M1R2:TRANS'))
    board.start()
    check(wait_for(lambda: value('RM:CAV:M1R1:DISC') == 0, 15), 'board back: DISC 0')
    put('RM:CAV:M1R2:CMD', 'reset')
    check(wait_for(lambda: state('M1R2:') == 'OFF'), 'reset after the outage -> OFF')

    # ---- Shell (st.cmd lines after iocInit) --------------------------------------------
    log = seq.text()
    check('2 machine(s)' in log and 'status RM:CAV:M1R2:' in log, 'seqShow lists the machines')
    check('machine cav-M1R1: (' in log and 'commands allowed now' in log and 'connections:' in log,
          'seqShow <machine> shows the machine')
    check('started; waiting for the PVs of state OFF' in log, 'seqLog prints the log')


def load_errors():
    env = server_env(SEQ + 20)
    dup = write_st('dup.cmd', '''seqLoad("$(TOP)/seq/cav.json", "SEQ=RM:,R=M1R1:")
seqLoad("$(TOP)/seq/cav.json", "SEQ=RM:,R=M1R1:")
iocInit()
''')
    r = subprocess.run([SEQAPP, '--no-shell', dup], env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, universal_newlines=True, timeout=20, cwd=WORK)
    check(r.returncode != 0 and "machine 'cav-M1R1:' is already loaded" in r.stdout and 'seqLoad failed' in r.stdout,
          'a duplicate machine stops the script: %r' % r.stdout[-300:])
    bad = os.path.join(WORK, 'bad.json')
    with open(os.path.join(TOP, 'seq', 'cav.json')) as f:
        text = re.sub(r'("to"\s*:\s*)"LOCKED"', r'\1"LOCKD"', f.read(), count=1)
    with open(bad, 'w') as f:
        f.write(text)
    st = write_st('bad.cmd', 'seqLoad("%s", "SEQ=RM:,R=M1R1:")\niocInit()\n' % bad)
    r = subprocess.run([SEQAPP, '--no-shell', st], env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, universal_newlines=True, timeout=20, cwd=WORK)
    check(r.returncode != 0 and "'LOCKD', which does not exist" in r.stdout,
          'a definition error stops the script with the loader message: %r' % r.stdout[-300:])


if __name__ == '__main__':
    sys.exit(main())
