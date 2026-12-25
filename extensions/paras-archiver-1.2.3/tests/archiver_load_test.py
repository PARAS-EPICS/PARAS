#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
Archiver sustained-load test: N waveforms x P points at R Hz from a real IOC
through paras-archiver into the chunk store, checked for zero loss.

    python3 tests/archiver_load_test.py <build-dir> <support.dbd> [seconds] [pvs] [points] [rate]
    (defaults: 60 s, 4 PVs, 4096 points, 50 Hz; PARAS_LOAD_SECONDS overrides the duration)

Element 0 of every waveform is a per-PV sequence number
(WaveformLoadGenerator), so the archive is checked waveform by waveform:
every update the archiver received must be in the archive exactly once;
with PARAS_LOAD_STRICT=1 (the make target's default) every completed put
must be there too: none merged in the IOC (monitor queue PARAS_LOAD_QUEUE,
default 8, asked with pvRequest record[queueSize]). Also
reported: the archiver's dropped count, highest queue depth, writer load,
and the stored rate. Reads the archive with tools/masar/paras_runs.py, as
the ML code would.
"""
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'tools', 'masar'))
import numpy as np  # noqa: E402
import paras_runs   # noqa: E402

PVA_TCP, PVA_UDP, CA_PORT = 18775, 18776, 18764


def main():
    build, dbd = sys.argv[1], sys.argv[2]
    seconds = float(os.environ.get('PARAS_LOAD_SECONDS', sys.argv[3] if len(sys.argv) > 3 else 60))
    npv = int(sys.argv[4]) if len(sys.argv) > 4 else 4
    points = int(sys.argv[5]) if len(sys.argv) > 5 else 4096
    rate = float(sys.argv[6]) if len(sys.argv) > 6 else 50
    scratch = tempfile.mkdtemp(prefix='paras-load-')
    pvs = ['LOAD:WF%d' % i for i in range(npv)]
    db = os.path.join(scratch, 'load.db')
    with open(db, 'w') as f:
        for pv in pvs:
            f.write('record(waveform, "%s") { field(FTVL, "DOUBLE") field(NELM, "%d") }\n' % (pv, points))
    env = dict(os.environ, EPICS_PVA_SERVER_PORT=str(PVA_TCP), EPICS_PVA_BROADCAST_PORT=str(PVA_UDP),
               EPICS_PVA_ADDR_LIST='127.0.0.1', EPICS_PVA_AUTO_ADDR_LIST='NO', EPICS_CA_SERVER_PORT=str(CA_PORT),
               EPICS_CA_REPEATER_PORT=str(CA_PORT + 1), EPICS_CA_ADDR_LIST='127.0.0.1', EPICS_CA_AUTO_ADDR_LIST='NO')
    sts, mts = os.path.join(scratch, 'sts'), os.path.join(scratch, 'mts')
    cfg = os.path.join(scratch, 'archiver.json')
    queue = int(os.environ.get('PARAS_LOAD_QUEUE', '8'))
    json.dump({'name': 'load', 'default_queue_size': queue, 'storage': {
        'type': 'chunks', 'batch_size': 200, 'flush_seconds': 0.2, 'max_queue': 20000,
        'spool_directory': os.path.join(scratch, 'spool'),
        'stages': [{'name': 'sts', 'directory': sts, 'partition': 'hour'},
                   {'name': 'mts', 'directory': mts, 'partition': 'day', 'retention_days': 7}]},
        'pvs': pvs}, open(cfg, 'w'))
    status = os.path.join(scratch, 'status.json')
    ioc = subprocess.Popen([os.path.join(build, 'CAPVAServerDemo'), db, dbd], env=env, stdin=subprocess.PIPE,
                           stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
    arch = None
    result = 1
    try:
        time.sleep(1.0)
        # Output to a file: a pipe nobody reads would fill and block the archiver's status printing.
        log = open(os.path.join(scratch, 'archiver.log'), 'w')
        arch = subprocess.Popen([os.path.join(build, 'paras-archiver'), '--config', cfg, '--status-seconds', '1',
                                 '--status-file', status], env=env, stdout=log, stderr=subprocess.STDOUT, text=True)
        time.sleep(2.0)
        print('load: %d PVs x %d points x %g Hz for %g s (%.1f MB/s of doubles), monitor queue %d'
              % (npv, points, rate, seconds, npv * points * 8 * rate / 1e6, queue))
        t0 = time.time()
        gen = subprocess.Popen([os.path.join(build, 'WaveformLoadGenerator'), '--pvs', ','.join(pvs), '--points',
                                str(points), '--rate', str(rate), '--seconds', str(seconds)], env=env,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        max_queue, busy = 0, []
        while gen.poll() is None:
            time.sleep(1.0)
            try:
                st = json.load(open(status))
                max_queue = max(max_queue, st['queued'])
                busy.append(st['writer_busy_percent'])
            except (OSError, ValueError):
                pass
        puts = json.loads(gen.stdout.read().strip().splitlines()[-1])
        elapsed = time.time() - t0
        # Let the writer drain, then stop (stop stores what is left).
        for _ in range(60):
            time.sleep(0.5)
            try:
                if json.load(open(status))['queued'] == 0:
                    break
            except (OSError, ValueError):
                pass
        arch.send_signal(signal.SIGINT)
        arch.wait(timeout=60)
        final = json.load(open(status))
        log.close()
        lines = open(os.path.join(scratch, 'archiver.log')).read().strip().splitlines()
        moves = [l.split('stages: ')[1].split('  last error')[0] for l in lines if 'stages: ' in l]
        # Every completed put in the archive exactly once, read as the ML code would.
        missing = dupes = 0
        stored = 0
        for pv in pvs:
            t, wf = paras_runs.read_waveforms([sts, mts], pv)
            seq = np.asarray(wf[:, 0]).astype(np.int64) if len(t) else np.zeros(0, dtype=np.int64)
            stored += len(seq)
            done = puts.get(pv, 0)
            want = set(range(1, done + 1))
            have = set(seq.tolist())
            missing += len(want - have)
            dupes += len(seq) - len(have)
            ok_shape = wf.shape[1] == points if len(t) else True
            if not ok_shape:
                missing += 1
        # Values that are not waveforms (the empty initial value on connect) are in the event files.
        other = sum(1 for pv in pvs for e in paras_runs.read_events([sts, mts], pv) if e.get('event') == 'value')
        mb = sum(os.path.getsize(os.path.join(dp, f)) for dp, _, fs in os.walk(sts) for f in fs) / 1e6
        rate_stored = stored / elapsed
        print('  puts completed %d of %d scheduled (late %d, failed %d)' %
              (sum(v for k, v in puts.items() if not k.startswith('_')), puts['_scheduled'] * npv, puts['_late'],
               puts['_failed']))
        print('  archived %d waveforms (%.0f/s, %.1f MB on disk), missing %d, duplicated %d' %
              (stored, rate_stored, mb, missing, dupes))
        print('  archiver: dropped %d, highest queue %d, writer busy %.1f%% average / %.1f%% peak' %
              (final['dropped'], max_queue, sum(busy) / max(1, len(busy)), max(busy or [0])))
        print('  IOC overruns reported to the archiver: %d' % final.get('ioc_overruns', 0))
        print('  stage mover: ' + (moves[-1] if moves else 'no partition ended during the run'))
        # The archiver must keep every update it received. Updates the IOC merged
        # before sending (its monitor queue holds one pending update per monitor)
        # never reach the archiver: reported, and fatal with PARAS_LOAD_STRICT=1.
        received_values = final['received']
        print('  archiver received %d updates; in the archive: %d waveforms + %d other values' %
              (received_values, stored, other))
        if missing:
            print('  WARNING: %d of %d waveforms (%.3f%%) were merged by the IOC before sending (its monitor queue '
                  'was full; generator late %d times) - not lost in the archiver' %
                  (missing, puts['_scheduled'] * npv, 100.0 * missing / max(1, puts['_scheduled'] * npv),
                   puts['_late']))
        strict = os.environ.get('PARAS_LOAD_STRICT') == '1'
        ok = (dupes == 0 and final['dropped'] == 0 and stored > 0 and stored + other == received_values and
              (missing == 0 or not strict))
        print('archiver load test: %s (%d x %d x %g Hz, %g s)' % ('PASS' if ok else 'FAIL', npv, points, rate, seconds))
        result = 0 if ok else 1
    finally:
        if arch and arch.poll() is None:
            arch.kill()
        if ioc.poll() is None:
            ioc.stdin.close()
            ioc.terminate()
            ioc.wait(timeout=10)
        shutil.rmtree(scratch, ignore_errors=True)
    return result


if __name__ == '__main__':
    sys.exit(main())
