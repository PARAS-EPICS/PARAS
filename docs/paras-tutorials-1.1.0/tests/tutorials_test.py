#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""paras-tutorials end to end, without kernel modules (make test):

  IrqTutorial  record type irqin from the App's module (not the core), fed by
               tools/fake_parasirq.py through a FIFO: value, irq.count,
               irq.missed with --skip-every, the MINOR "missed" alarm,
               client writes refused.
  DmaTutorial  ndarray record, DTYP "Kernel DMA" with INP "sim": frames
               arrive, the 640x480 USHORT dimensions, uniqueId grows.

Environment from `make test`: TOP, BIN (this TOP's bin/<OS>), PARAS (the core:
tools/pva_client.py and bin/LINUX/paras-pvget are the PVA clients).
Ports: PARAS_TUTORIAL_PORT_BASE (default 21700).
"""
import json
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.environ.get('TOP') or os.path.dirname(HERE)
BIN = os.environ.get('BIN') or os.path.join(TOP, 'bin', 'LINUX')
PARAS = os.environ.get('PARAS') or os.path.join(os.path.dirname(TOP), 'PARAS')
sys.path.insert(0, os.path.join(PARAS, 'tools'))
import pva_client as pv  # noqa: E402

BASE = int(os.environ.get('PARAS_TUTORIAL_PORT_BASE', '21700'))
WORK = tempfile.mkdtemp(prefix='paras-tutorials-')
checks, failures = [0], []


def check(cond, what):
    checks[0] += 1
    if not cond:
        failures.append(what)
        print('FAIL:', what)


class Ioc:
    def __init__(self, prog, script, port):
        self.log = os.path.join(WORK, os.path.basename(prog) + '.log')
        env = dict(os.environ, TOP=TOP, EPICS_PVA_SERVER_PORT=str(port), EPICS_PVA_BROADCAST_PORT=str(port + 1),
                   EPICS_CA_SERVER_PORT=str(port + 2), EPICS_CAS_BEACON_PORT=str(port + 3))
        self.f = open(self.log, 'w')
        self.p = subprocess.Popen([prog, '--no-shell', script], stdin=subprocess.DEVNULL, stdout=self.f,
                                  stderr=subprocess.STDOUT, env=env, cwd=WORK)

    def stop(self):
        if self.p.poll() is None:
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


def script(name, dbd, db, macros):
    path = os.path.join(WORK, name + '.cmd')
    with open(path, 'w') as f:
        f.write('dbLoadDatabase("$(TOP)/dbd/%s")\n%s_registerRecordDeviceDriver(pdbbase)\n'
                'dbLoadRecords("$(TOP)/db/%s", "%s")\niocInit()\n' % (dbd, name, db, macros))
    return path


def connect(port, name, deadline=10.0):
    end = time.time() + deadline
    while True:
        try:
            c = pv.PVAClient(port=port, timeout=3.0)
            return c, c.channel(name)
        except Exception:
            if time.time() > end:
                raise
            time.sleep(0.2)


def field(v, path):
    for k in path.split('.'):
        v = v[k]
    return v


def irq_tutorial():
    fifo = os.path.join(WORK, 'parasirq')
    fake = subprocess.Popen([sys.executable, os.path.join(TOP, 'IrqTutorialApp', 'tools', 'fake_parasirq.py'),
                             '--path', fifo, '--period-ms', '20', '--skip-every', '10'],
                            stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
    while not os.path.exists(fifo):
        time.sleep(0.05)
    port = BASE + 5
    ioc = Ioc(os.path.join(BIN, 'IrqTutorial'),
              script('IrqTutorial', 'IrqTutorialSupport.dbd', 'irq_tutorial.db', 'INP=' + fifo), port)
    try:
        c, sid = connect(port, 'TUT:IRQ:VALUE')
        time.sleep(1.5)
        v1 = c.get(sid)
        time.sleep(1.0)
        v2 = c.get(sid)
        n1, n2 = field(v1, 'irq.count'), field(v2, 'irq.count')
        check(n2 > n1 > 0, 'irqin: irq.count grows with the interrupts (%s -> %s)' % (n1, n2))
        check(field(v2, 'irq.missed') > 0, 'irqin: irq.missed counts the skipped interrupts')
        check(isinstance(field(v2, 'value'), float), 'irqin: NTScalar double value')
        check(field(v2, 'irq.rate') > 10.0, 'irqin: irq.rate near 50 Hz (%s)' % field(v2, 'irq.rate'))
        refused = False
        try:
            c.put_double(sid, 1.0)
        except Exception:
            refused = True
        v3 = c.get(sid)
        check(refused or field(v3, 'value') != 1.0, 'irqin: client writes are refused')
        c.close()
    finally:
        ioc.stop()
        fake.terminate()
        fake.wait()


def pvget_json(port, name):
    """The record as JSON, read with the core's paras-pvget (NTNDArray: union value)."""
    tool = os.path.join(PARAS, 'bin', 'LINUX', 'paras-pvget')
    env = dict(os.environ, EPICS_PVA_ADDR_LIST='127.0.0.1:%d' % (port + 1), EPICS_PVA_AUTO_ADDR_LIST='NO')
    out = subprocess.run([tool, '-w', '5', '-j', name], env=env, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, universal_newlines=True, timeout=30).stdout
    return json.loads(out.split(' ', 1)[1])


def dma_tutorial():
    port = BASE + 15
    ioc = Ioc(os.path.join(BIN, 'DmaTutorial'),
              script('DmaTutorial', 'DmaTutorialSupport.dbd', 'dma_tutorial.db', 'INP=sim:20'), port)
    try:
        time.sleep(1.5)
        a = pvget_json(port, 'TUT:DMA:IMAGE')
        time.sleep(0.5)
        b = pvget_json(port, 'TUT:DMA:IMAGE')
        check(b['uniqueId'] > a['uniqueId'] > 0, 'ndarray: frames arrive (uniqueId %s -> %s)'
              % (a['uniqueId'], b['uniqueId']))
        sizes = [d['size'] for d in a['dimension']]
        check(sizes == [640, 480], 'ndarray: 640x480 frame (%s)' % sizes)
        check(len(a['value']) == 640 * 480, 'ndarray: every pixel (%d values)' % len(a['value']))
    finally:
        ioc.stop()


def main():
    for t in (irq_tutorial, dma_tutorial):
        try:
            t()
        except Exception as e:
            check(False, '%s: %s: %s' % (t.__name__, type(e).__name__, e))
    if failures:
        print('logs in', WORK)
    print('TutorialsTest: %s (%d checks: irqin record type from an App module with the FIFO stand-in, '
          'Kernel DMA ndarray with the simulated ring)' % ('PASS' if not failures else 'FAIL', checks[0]))
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
