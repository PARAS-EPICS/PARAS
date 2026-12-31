#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
Run control end to end, through the PVs the RunManager console uses: seqApp
with linac-op and three cavity machines, run control (seqRunSetup), and a
simulated board (db/sim-board.db, db/sim-machine.db: RF on gives field, LOCK locks).

    make test

Covered: the queue (add, refusals, remove), start, a breakpoint, step, resume,
a run to DONE with results and counts, go-safe, an error that pauses the run
(check false) with resume refused and retry after the cause is fixed, pause
inside a wait and resume, run from a later step (earlier steps Skipped), stop,
and the control words refused with their reasons.
Ports: PSEQ_TEST_PORT_BASE + 100 (default 21800).
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.environ.get('TOP') or os.path.dirname(os.path.dirname(HERE))
PARAS = os.environ.get('PARAS')
if not PARAS:
    for line in open(os.path.join(TOP, 'configure', 'RELEASE')):
        if line.startswith('PARAS ='):
            PARAS = line.split('=', 1)[1].strip()
BIN = os.environ.get('BIN') or os.path.join(TOP, 'bin', 'LINUX')
PBIN = os.path.join(PARAS, 'bin', 'LINUX')
BASE = int(os.environ.get('PSEQ_TEST_PORT_BASE', '21700')) + 100
BOARD, SEQ = BASE, BASE + 10
WORK = tempfile.mkdtemp(prefix='pseqrun-')
failures, checks = [], [0]


def check(cond, what):
    checks[0] += 1
    if not cond:
        failures.append(what)
        print('FAIL:', what)
    return cond


def tool(args, port):
    env = dict(os.environ, EPICS_PVA_ADDR_LIST='127.0.0.1:%d' % (port + 1), EPICS_PVA_AUTO_ADDR_LIST='NO')
    r = subprocess.run(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True,
                       timeout=30)
    return r.returncode, r.stdout


def value(name, port=SEQ):
    rc, out = tool([os.path.join(PBIN, 'paras-pvget'), '-w', '3', '-j', name], port)
    try:
        v = json.loads(out.split(None, 1)[1]).get('value')
    except (IndexError, ValueError):
        return None
    return v.get('index') if isinstance(v, dict) else v


def put(name, v, port=SEQ):
    return tool([os.path.join(PBIN, 'paras-pvput'), name, str(v)], port)


# Send a run control word (start, pause, ...) through the RUN:CTRL record,
# as the RunManager console does.
def ctrl(word):
    return put('RM:RUN:CTRL', word)


# Poll until fn() is true: runs advance asynchronously on the IOC.
def wait_for(fn, timeout=15.0):
    end = time.time() + timeout
    while time.time() < end:
        if fn():
            return True
        time.sleep(0.1)
    return bool(fn())


def run_state():
    return value('RM:RUN:STATE')


def as_list(v):
    return v if isinstance(v, list) else ([] if v in (None, '') else [v])


# The run's step table, from the parallel TREE:* waveforms: one row per
# step with its path, result, duration and message.
def tree():
    return dict(zip(as_list(value('RM:RUN:TREE:PATH')), as_list(value('RM:RUN:TREE:RESULT'))))


def reset_machines():
    """go-safe, then the operational machine back to OFF."""
    check(put('RM:QUEUE:ADD', 'go-safe')[0] == 0, 'queue go-safe')
    ctrl('start')
    check(wait_for(lambda: run_state() == 'DONE'), 'go-safe DONE')
    put('RM:OP:CMD', 'reset')
    check(wait_for(lambda: value('RM:OP:STATE') == 'OFF'), 'operational machine reset to OFF')


def main():
    db, mdb = os.path.join(HERE, 'db', 'sim-board.db'), os.path.join(HERE, 'db', 'sim-machine.db')
    env = dict(os.environ, EPICS_PVA_SERVER_PORT=str(BOARD), EPICS_PVA_BROADCAST_PORT=str(BOARD + 1))
    board = subprocess.Popen([os.path.join(PBIN, 'paras-ioc'), '--no-shell', '-m', 'R=SB:', db, '-m', 'R=M1R1:', db,
                              '-m', 'R=M1R2:', db, mdb], env=env, stdout=open(os.path.join(WORK, 'board.log'), 'w'),
                             stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, cwd=WORK)
    st = os.path.join(WORK, 'st.cmd')
    with open(st, 'w') as f:
        f.write('''epicsEnvSet("TOP", "%s")
epicsEnvSet("SEQ", "RM:")
seqLoad("$(TOP)/seq/linac-op.json", "SEQ=RM:,MPS=MPS:,RF=RF:,BEAM=BEAM:,NCAV=1")
seqLoad("$(TOP)/seq/cav.json", "SEQ=RM:,R=SB:")
seqLoad("$(TOP)/seq/cav.json", "SEQ=RM:,R=M1R1:")
seqLoad("$(TOP)/seq/cav.json", "SEQ=RM:,R=M1R2:")
seqRunSetup("RM:", "LINAC", "$(TOP)/seq")
iocInit()
seqRunShow
''' % TOP)
    time.sleep(1)
    env = dict(os.environ, EPICS_PVA_SERVER_PORT=str(SEQ), EPICS_PVA_BROADCAST_PORT=str(SEQ + 1),
               EPICS_PVA_ADDR_LIST='127.0.0.1:%d' % (BOARD + 1), EPICS_PVA_AUTO_ADDR_LIST='NO')
    seq = subprocess.Popen([os.path.join(BIN, 'seqApp'), '--no-shell', st], env=env, cwd=WORK,
                           stdout=open(os.path.join(WORK, 'seq.log'), 'w'), stderr=subprocess.STDOUT,
                           stdin=subprocess.DEVNULL)
    try:
        run()
    finally:
        for p in (seq, board):
            p.terminate()
            try:
                p.wait(5)
            except subprocess.TimeoutExpired:
                p.kill()
    log = open(os.path.join(WORK, 'seq.log')).read()
    check('run control: IDLE' in log, 'seqRunShow after iocInit')
    if failures:
        print('test_seqrun: FAIL (%d of %d checks); logs in %s' % (len(failures), checks[0], WORK))
        return 1
    shutil.rmtree(WORK, ignore_errors=True)
    print('test_seqrun: PASS (%d checks: queue, breakpoint, step, resume, done, go-safe, error and retry, '
          'pause in a wait, run from, stop, refusals)' % checks[0])
    return 0


def run():
    check(wait_for(lambda: value('RM:OP:STATE') == 'OFF' and value('RM:CAV:M1R2:STATE') == 'OFF'),
          'machines in OFF')
    check(run_state() == 'IDLE' and as_list(value('RM:RUN:CMDS')) == [], 'IDLE, nothing to start')

    # ---- queue -------------------------------------------------------------------
    rc, out = put('RM:QUEUE:ADD', 'nosuch')
    check(rc != 0 and 'nosuch.json: cannot open' in out, 'unknown sequence refused: %r' % out.strip())
    rc, out = ctrl('resume')
    check(rc != 0 and 'resume not allowed: no run' in out, 'resume without a run refused: %r' % out.strip())
    rc, out = ctrl('fly')
    check(rc != 0 and "unknown control 'fly'" in out, 'unknown control refused')
    check(put('RM:QUEUE:ADD', 'linac-turn-on RESONATORS=SB')[0] == 0, 'queue linac-turn-on for SB')
    check(as_list(value('RM:QUEUE:SEQ')) == ['linac-turn-on'] and
          as_list(value('RM:QUEUE:MACROS')) == ['RESONATORS=SB'], 'queue shows the run and its macros')
    check(as_list(value('RM:RUN:CMDS')) == ['start', 'break', 'clear'], 'start (and breakpoints) allowed with a run waiting')
    t = tree()
    check(len(t) == 9 and set(t.values()) == {'Pending'}, 'the queued run is shown before Start, all Pending: %s' % t)
    check(run_state() == 'IDLE' and 'is next' in str(value('RM:RUN:MSG')), 'IDLE, message names the next run')
    rc, out = ctrl('break Nowhere/x')
    check(rc != 0 and 'is not a step of' in out, 'breakpoint on an unknown step refused before Start')
    check(ctrl('break Resonators/SB/wait AMPER')[0] == 0 and ctrl('clear Resonators/SB/wait AMPER')[0] == 0
          and as_list(value('RM:RUN:BREAK')) == [], 'breakpoint set and cleared before Start')

    # ---- breakpoint, step, resume, done -------------------------------------------
    check(ctrl('break Resonators/SB/lock')[0] == 0, 'breakpoint set before Start')
    check(ctrl('start')[0] == 0, 'start')
    check(as_list(value('RM:RUN:BREAK')) == ['Resonators/SB/lock'], 'the breakpoint stays at Start')
    check(wait_for(lambda: run_state() == 'PAUSED'), 'paused')
    check(value('RM:RUN:STEP') == 'Resonators/SB/lock' and 'breakpoint at Resonators/SB/lock' in
          str(value('RM:RUN:MSG')), 'paused at the breakpoint: %s' % value('RM:RUN:MSG'))
    t = tree()
    check(t.get('Resonators/SB/wait AMPER') == 'Success' and t.get('Resonators/SB/lock') == 'Paused',
          'tree: SB wait AMPER Success, lock Paused')
    durs = dict(zip(as_list(value('RM:RUN:TREE:PATH')), as_list(value('RM:RUN:TREE:DUR'))))
    check(durs.get('Resonators/SB/wait AMPER', '').startswith('2.'), 'held 2 s: %s' % durs.get(
        'Resonators/SB/wait AMPER'))
    check(as_list(value('RM:RUN:BREAK')) == ['Resonators/SB/lock'], 'RUN:BREAK lists the breakpoint')
    rc, out = ctrl('retry')
    check(rc != 0 and 'did not fail' in out, 'retry refused when nothing failed: %r' % out.strip())
    check(ctrl('step')[0] == 0, 'step')
    check(wait_for(lambda: value('RM:RUN:STEP') == 'End/RF READY' and run_state() == 'PAUSED'),
          'one step: SB locked, paused before End/RF READY')
    check(value('RM:CAV:SB:STATE') == 'LOCKED', 'cav-SB: LOCKED')
    check(ctrl('resume')[0] == 0, 'resume')
    check(wait_for(lambda: run_state() == 'DONE'), 'run DONE')
    check(value('RM:OP:STATE') == 'RF READY', 'operational machine RF READY')
    check(as_list(value('RM:RUN:BREAK')) == [], 'breakpoints cleared when the run finished')
    counts = value('RM:RUN:COUNTS')
    check(counts == [9, 0, 0, 0, 0], 'counts: 9 success: %s' % counts)
    check(as_list(value('RM:QUEUE:STATE')) == ['done'], 'queue: done')
    check(any('started by a console' in l for l in as_list(value('RM:RUN:LOG'))), 'log names the start')
    rc, out = ctrl('stop')
    check(rc != 0 and 'stop not allowed: the run is DONE' in out, 'stop after DONE refused')
    reset_machines()

    # ---- error, resume refused, retry ---------------------------------------------
    put('MPS:PERMIT', 0, BOARD)
    put('RM:QUEUE:ADD', 'linac-turn-on RESONATORS=SB')
    ctrl('start')
    check(wait_for(lambda: run_state() == 'PAUSED'), 'permit off: the check fails, the run pauses')
    check(tree().get('Init/Check MPS permit') == 'Error', 'Check MPS permit: Error')
    check('MPS:PERMIT == 1' in str(value('RM:RUN:MSG')), 'message names the check: %s' % value('RM:RUN:MSG'))
    cmds = as_list(value('RM:RUN:CMDS'))
    check('retry' in cmds and 'resume' not in cmds, 'after an error: retry, no resume: %s' % cmds)
    rc, out = ctrl('resume')
    check(rc != 0 and 'the step failed; retry, skip or stop' in out, 'resume refused: %r' % out.strip())
    put('MPS:PERMIT', 1, BOARD)
    check(ctrl('retry')[0] == 0, 'retry')

    # ---- pause inside a wait, resume -----------------------------------------------
    check(wait_for(lambda: value('RM:RUN:STEP') == 'Resonators/SB/wait AMPER'), 'reaches SB wait AMPER')
    check(ctrl('pause')[0] == 0, 'pause during the wait')
    check(wait_for(lambda: run_state() == 'PAUSED'), 'paused in the wait')
    check(tree().get('Resonators/SB/wait AMPER') == 'Paused', 'the wait shows Paused')
    g = str(value('RM:RUN:GUARD'))
    check(g == '', 'no guard text while paused: %r' % g)
    check(ctrl('resume')[0] == 0, 'resume')
    check(wait_for(lambda: run_state() == 'DONE'), 'run DONE after retry, pause, resume')
    check(value('RM:RUN:COUNTS') == [9, 0, 0, 0, 0], 'the retried check counts as Success')
    reset_machines()

    # ---- remove, run from, stop ----------------------------------------------------
    put('RM:QUEUE:ADD', 'linac-turn-on RESONATORS=SB M1R1')
    put('RM:QUEUE:ADD', 'go-safe')
    ids = as_list(value('RM:QUEUE:ID'))
    check(len(ids) == 3, 'queue: the finished run and two waiting: %s' % ids)
    check(put('RM:QUEUE:REMOVE', ids[-1])[0] == 0, 'remove the waiting go-safe')
    rc, out = put('RM:QUEUE:REMOVE', 'LINAC-0000-00-00-99')
    check(rc != 0 and 'no run' in out, 'remove an unknown run refused')
    ctrl('start')
    ctrl('pause')
    check(wait_for(lambda: run_state() == 'PAUSED'), 'paused early')
    rc, out = ctrl('from Nope/x')
    check(rc != 0 and "'Nope/x' is not a step" in out, 'run from an unknown step refused')
    paused_at = value('RM:RUN:STEP')
    check(ctrl('from Resonators/M1R1/rfon')[0] == 0, 'run from M1R1 rfon (paused at %s)' % paused_at)
    check(ctrl('break End/RF READY')[0] == 0, 'breakpoint at End/RF READY')
    check(wait_for(lambda: run_state() == 'PAUSED' and value('RM:RUN:STEP') == 'End/RF READY'),
          'M1R1 done, paused at the End breakpoint')
    t = tree()
    check(t.get('Resonators/SB/lock') == 'Skipped' and t.get(paused_at) == 'Skipped',
          'steps from %s to M1R1 rfon Skipped by run-from' % paused_at)
    check(t.get('Resonators/M1R1/lock') == 'Success', 'M1R1 locked')
    rc, out = put('RM:QUEUE:REMOVE', as_list(value('RM:QUEUE:ID'))[0])
    check(rc != 0 and 'stop it first' in out, 'the current run cannot be removed')
    check(ctrl('stop')[0] == 0, 'stop')
    check(wait_for(lambda: run_state() == 'STOPPED'), 'STOPPED')
    check(as_list(value('RM:QUEUE:STATE')) == ['stopped'], 'queue: stopped')
    check(value('RM:CAV:SB:STATE') != 'LOCKED', 'cav-SB not locked: its lock was skipped')


if __name__ == '__main__':
    sys.exit(main())
