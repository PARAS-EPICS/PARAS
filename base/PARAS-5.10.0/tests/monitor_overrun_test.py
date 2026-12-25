#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""Monitor queue and overrun bits over the wire (PARAS PVA server and client).

A slow subscriber (MonitorOverrunProbe) watches a 4096-point waveform that
WaveformLoadGenerator puts to fast; element 0 counts the puts. Every event
after a missing put must carry the overrun bit, and no other event may:
checked with the default queue (1) and a queue of 32. A subscriber that keeps
up must see every put and no overrun bit.

    python3 tests/monitor_overrun_test.py <build dir> <support.dbd>
"""
import json
import os
import subprocess
import sys
import tempfile
import time

PVA_TCP, PVA_UDP, CA_PORT = 18275, 18276, 18264


def main():
    build, dbd = sys.argv[1:3]
    scratch = tempfile.mkdtemp(prefix='paras-overrun-')
    db = os.path.join(scratch, 'wf.db')
    with open(db, 'w') as f:
        f.write('record(waveform, "OV:WF") { field(FTVL, "DOUBLE") field(NELM, "4096") }\n')
    env = dict(os.environ, EPICS_PVA_SERVER_PORT=str(PVA_TCP), EPICS_PVA_BROADCAST_PORT=str(PVA_UDP),
               EPICS_PVA_ADDR_LIST='127.0.0.1', EPICS_PVA_AUTO_ADDR_LIST='NO', EPICS_CA_SERVER_PORT=str(CA_PORT),
               EPICS_CA_REPEATER_PORT=str(CA_PORT + 1), EPICS_CA_ADDR_LIST='127.0.0.1', EPICS_CA_AUTO_ADDR_LIST='NO')
    ioc = subprocess.Popen([os.path.join(build, 'CAPVAServerDemo'), db, dbd], env=env, stdin=subprocess.PIPE,
                           stdout=open(os.path.join(scratch, 'ioc.log'), 'w'), stderr=subprocess.STDOUT)
    failures = []
    try:
        time.sleep(1.0)
        # (queue, callback sleep ms, put rate Hz, seconds of puts, expect gaps)
        cases = [(1, 20, 400, 6, True), (32, 20, 400, 6, True), (8, 0, 50, 4, False)]
        for queue, sleep_ms, rate, seconds, expect_gaps in cases:
            probe = subprocess.Popen([os.path.join(build, 'MonitorOverrunProbe'), 'OV:WF', str(queue), str(sleep_ms),
                                      str(seconds + 3)], env=env, stdout=subprocess.PIPE, text=True)
            time.sleep(0.8)
            subprocess.run([os.path.join(build, 'WaveformLoadGenerator'), '--pvs', 'OV:WF', '--points', '4096',
                            '--rate', str(rate), '--seconds', str(seconds)], env=env, check=True,
                           stdout=subprocess.DEVNULL)
            out, _ = probe.communicate(timeout=60)
            r = json.loads(out.strip().splitlines()[-1])
            print('  queue %2d, callback %2d ms, %3d puts/s: %d events, %d after a gap, %d with overrun bits, '
                  '%d mismatched' % (queue, sleep_ms, rate, r['events'], r['gaps'], r['flagged'], r['mismatched']))
            if r['events'] == 0 or r['mismatched'] != 0 or r['flagged'] != r['gaps']:
                failures.append('queue %d: overrun bits do not match the gaps' % queue)
            if expect_gaps and r['gaps'] == 0:
                failures.append('queue %d: the slow subscriber saw no merging (test did not stress)' % queue)
            # +1: the initial event carries the previous case's last waveform.
            if not expect_gaps and (r['gaps'] != 0 or r['events'] not in (rate * seconds, rate * seconds + 1)):
                failures.append('queue %d: a subscriber that keeps up lost updates' % queue)
    finally:
        ioc.stdin.close()
        ioc.terminate()
        ioc.wait(timeout=10)
    for f in failures:
        print('FAIL ' + f)
    print('monitor overrun test: %s' % ('FAIL' if failures else 'PASS'))
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
