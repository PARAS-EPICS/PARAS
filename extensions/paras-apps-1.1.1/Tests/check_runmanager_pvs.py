#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
The PV side of the RunManager console, without Qt: starts the demo (the
simulated board IOC and seqApp with linac-op, three cavity machines and run
control) and checks every PV the console reads or writes, the way the console
uses it, through a real run.

    python3 Tests/check_runmanager_pvs.py PARAS PSEQ_TOP

PARAS: the PARAS tree (bin/LINUX/paras-ioc, paras-pvget, paras-pvput);
PSEQ_TOP: paras-sequencer 0.3.0 or later, built (bin/LINUX/seqApp).
Ports: RUNMANAGER_TEST_PORT_BASE (default 22200).
"""
import configparser
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

PARAS, PSEQ = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
HERE = os.path.dirname(os.path.abspath(__file__))
SIMDB = os.path.join(HERE, '..', 'sims', 'softApp', 'Db')                 # the demo machine's records
SIMIOC = os.path.join(HERE, '..', 'sims', 'iocBoot', 'iocrunmanager')    # seqapp.cmd
APP = os.path.join(HERE, '..', 'Apps', 'RunManager')
SRC = os.path.join(HERE, '..', 'Apps', 'RunManager', 'runwindow.cpp')
BIN = os.path.join(PARAS, 'bin', 'LINUX')
BASE = int(os.environ.get('RUNMANAGER_TEST_PORT_BASE', '22200'))
BOARD, SEQ = BASE, BASE + 20
WORK = tempfile.mkdtemp(prefix='rm-')
failures, checks = [], [0]


def check(cond, what):
    checks[0] += 1
    if not cond:
        failures.append(what)
        print('FAIL:', what)


def start(tag, args, port, search=None, cwd=None, env_extra=None):
    env = dict(os.environ, EPICS_PVA_SERVER_PORT=str(port), EPICS_PVA_BROADCAST_PORT=str(port + 1))
    if search:
        env.update(EPICS_PVA_ADDR_LIST='127.0.0.1:%d' % (search + 1), EPICS_PVA_AUTO_ADDR_LIST='NO')
    env.update(env_extra or {})
    log = open(os.path.join(WORK, tag + '.log'), 'w')
    return subprocess.Popen(args, env=env, cwd=cwd or WORK, stdin=subprocess.DEVNULL, stdout=log,
                            stderr=subprocess.STDOUT)


def tool(args):
    env = dict(os.environ, EPICS_PVA_ADDR_LIST='127.0.0.1:%d 127.0.0.1:%d' % (SEQ + 1, BOARD + 1),
               EPICS_PVA_AUTO_ADDR_LIST='NO')
    r = subprocess.run(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True,
                       timeout=30)
    return r.returncode, r.stdout


def get(name):
    rc, out = tool([os.path.join(BIN, 'paras-pvget'), '-w', '3', '-j', name])
    try:
        return json.loads(out.split(None, 1)[1])
    except (IndexError, ValueError):
        return None


def value(name):
    d = get(name)
    if d is None:
        return None
    v = d.get('value')
    return v.get('index') if isinstance(v, dict) else v


def put(name, v):
    return tool([os.path.join(BIN, 'paras-pvput'), name, str(v)])


def wait_for(fn, timeout=8.0):
    end = time.time() + timeout
    while time.time() < end:
        if fn():
            return True
        time.sleep(0.1)
    return bool(fn())


def main():
    procs = []
    try:
        db = os.path.join(SIMDB, 'runmanager_board.db')
        procs.append(start('board', [os.path.join(BIN, 'paras-ioc'), '--no-shell', '-m', 'R=SB:', db, '-m', 'R=M1R1:',
                                     db, '-m', 'R=M1R2:', db, os.path.join(SIMDB, 'runmanager_machine.db')], BOARD))
        time.sleep(1)
        procs.append(start('seq', [os.path.join(PSEQ, 'bin', 'LINUX', 'seqApp'), '--no-shell', 'seqapp.cmd'], SEQ,
                           search=BOARD, cwd=SIMIOC, env_extra={'PSEQ': PSEQ}))
        run()
    finally:
        for p in procs:
            p.terminate()
            try:
                p.wait(5)
            except subprocess.TimeoutExpired:
                p.kill()
    if failures:
        print('check_runmanager_pvs: FAIL (%d of %d); logs in %s' % (len(failures), checks[0], WORK))
        return 1
    shutil.rmtree(WORK, ignore_errors=True)
    print('check_runmanager_pvs: PASS (%d checks: every PV the console uses, operational strip, machine '
          'commands and refusals, a run: toolbar, tree, breakpoint, queue, results)' % checks[0])
    return 0


def run():
    cfg = configparser.ConfigParser()
    cfg.read(os.path.join(APP, 'runmanager-demo.ini'))
    prefix = cfg['RunManager']['prefix']
    op = cfg['RunManager']['operational']
    machines = [m.strip() for m in cfg['Subsystems']['RF'].split(',')]
    states = [s.strip() for s in cfg['RunManager']['operationalStates'].split(',')]

    # ---- every PV the console registers exists ------------------------------------
    src = open(SRC).read()
    run_pvs = sorted(set(w for w in __import__('re').findall(r'"((?:RUN|QUEUE):[A-Z:]+)"', src)))
    check(len(run_pvs) >= 20, 'console source names the run PVs: %s' % run_pvs)
    check(wait_for(lambda: value(op + 'STATE') == 'OFF', 15), 'operational machine in OFF: %s' % value(op + 'STATE'))
    for m in machines:
        check(wait_for(lambda: value(m + 'STATE') == 'OFF', 10), '%s in OFF' % m)
    for name in run_pvs:
        check(get(prefix + name) is not None, 'run PV %s%s is served by seqApp' % (prefix, name))
    for m in machines + [op]:
        for s in ('STATE', 'CMD', 'CMDS', 'MSG', 'SINCE', 'TYPE', 'ENABLE'):
            check(get(m + s) is not None, 'machine PV %s%s is served' % (m, s))

    # ---- operational strip ----------------------------------------------------------
    check(value(op + 'STATE') in states, 'the operational state is one of the strip chips')
    rc, out = put(op + 'CMD', cfg['RunManager']['safeCommand'])
    check(rc != 0 and 'go_safe not allowed in OFF' in out, 'Go to Safe in OFF: refused with the reason: %r' % out)
    put(op + 'CMD', 'standby')
    check(wait_for(lambda: value(op + 'STATE') == 'STANDBY'), 'standby -> STANDBY')
    rc, out = put(op + 'CMD', 'go_safe')
    check(rc == 0 and wait_for(lambda: value(op + 'STATE') == 'SAFE'), 'Go to Safe from STANDBY -> SAFE')
    d = get(op + 'STATE')
    check(d and d['alarm']['severity'] == 2,
          'SAFE is a fault state (on_disconnect names it): MAJOR alarm, also when reached by Go to Safe')
    check(wait_for(lambda: value('BEAM:ENABLE') == 0), 'SAFE entry: beam off')
    put(op + 'CMD', 'reset')
    put(op + 'CMD', 'standby')
    put(op + 'CMD', 'rf_on')
    check(wait_for(lambda: value(op + 'STATE') == 'RF TURN-ON'), 'rf_on -> RF TURN-ON (a state name with spaces)')
    check(value(op + 'CMDS') == 'go_safe' or value(op + 'CMDS') == ['go_safe'],
          'RF TURN-ON: only go_safe by command (a one-element array): %s' % value(op + 'CMDS'))
    for r in ('SB:', 'M1R1:', 'M1R2:'):
        put(r + 'LLRF:LOCKED', 1)            # the board's calc counts them
    check(wait_for(lambda: value(op + 'STATE') == 'RF READY', 6), 'all 3 locked for 2 s -> RF READY')
    put('MPS:PERMIT', 0)
    check(wait_for(lambda: value(op + 'STATE') == 'SAFE'), 'permit lost -> SAFE')
    put('MPS:PERMIT', 1)

    # ---- a machine: commands now, a refusal, enable ------------------------------------
    m = machines[1]
    check(value(m + 'CMDS') in ('rfon', ['rfon']), 'CMDS of %s in OFF: %s' % (m, value(m + 'CMDS')))
    rc, out = put(m + 'CMD', 'lock')
    check(rc != 0 and 'lock not allowed in OFF' in out, 'command line: lock refused with the reason')
    put(m + 'ENABLE', 0)
    check(wait_for(lambda: value(m + 'CMDS') == []), 'disabled: CMDS empty (an empty array, shown as "none")')
    put(m + 'ENABLE', 1)
    check(wait_for(lambda: value(m + 'CMDS') in ('rfon', ['rfon'])), 'enabled again: rfon')
    check(str(value(m + 'TYPE')).endswith('seq/cav.json'), 'TYPE: %s' % value(m + 'TYPE'))

    # ---- run panels: a real run --------------------------------------------------------
    put(op + 'CMD', 'reset')
    check(wait_for(lambda: value(op + 'STATE') == 'OFF'), 'operational machine back to OFF')
    check(value(prefix + 'RUN:STATE') == 'IDLE', 'RUN:STATE IDLE')
    rc, out = put(prefix + 'QUEUE:ADD', cfg['RunManager']['sequences'].split(',')[0].strip())
    check(rc == 0, 'Queue a run: the first sequence of the settings: %r' % out)
    check(value(prefix + 'RUN:CMDS') == ['start', 'break', 'clear'], 'toolbar: Start and Breakpoint enabled')
    paths = value(prefix + 'RUN:TREE:PATH')
    check(isinstance(paths, list) and len(paths) == 15 and
          set(value(prefix + 'RUN:TREE:RESULT')) == {'Pending'}, 'the queued run fills the tree before Start')
    put(prefix + 'RUN:CTRL', 'break Resonators/M1R1/lock')     # before Start, as the console allows
    put(prefix + 'RUN:CTRL', 'start')
    check(wait_for(lambda: value(prefix + 'RUN:STATE') == 'PAUSED', 20), 'paused at the breakpoint')
    paths = value(prefix + 'RUN:TREE:PATH')
    for col in ('RESULT', 'DUR', 'MSG'):
        v = value(prefix + 'RUN:TREE:' + col)
        check(isinstance(v, list) and len(v) == len(paths), 'tree column %s matches the paths' % col)
    check(value(prefix + 'RUN:STEP') == 'Resonators/M1R1/lock' and 'Resonators/M1R1/lock' in paths,
          'RUN:STEP is the breakpoint, a path of the tree')
    check(value(prefix + 'RUN:BREAK') in ('Resonators/M1R1/lock', ['Resonators/M1R1/lock']), 'RUN:BREAK')
    cmds = value(prefix + 'RUN:CMDS')
    check(isinstance(cmds, list) and 'step' in cmds and 'start' not in cmds, 'controls allowed when PAUSED')
    rc, out = put(prefix + 'RUN:CTRL', 'retry')
    check(rc != 0 and 'did not fail' in out, 'a refused control carries the reason (shown by the console)')
    for col in ('ID', 'SEQ', 'MACROS', 'WHO', 'START', 'STATE'):
        v = value(prefix + 'QUEUE:' + col)
        check(v is not None, 'queue column %s' % col)
    put(prefix + 'RUN:CTRL', 'resume')
    check(wait_for(lambda: value(prefix + 'RUN:STATE') == 'DONE', 20), 'run DONE')
    check(value(op + 'STATE') == 'RF READY', 'operational strip: RF READY')
    c = value(prefix + 'RUN:COUNTS')
    check(isinstance(c, list) and len(c) == 5 and c[0] >= 14, 'results counts: %s' % c)
    check(isinstance(value(prefix + 'RUN:LOG'), list), 'results log lines')


if __name__ == '__main__':
    sys.exit(main())
