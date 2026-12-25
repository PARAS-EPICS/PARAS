#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
Archive retrieval end to end, for every DBLayer backend that can run here:

  PARAS IOC (CAPVAServerDemo) -> paras-archiver -> files | PostgreSQL | Redis
  -> paras-archive (CLI, direct)           values at a time, history, snapshots
  -> paras-archive-service (pvAccess RPC)  the same through pvcall and
                                           paras-archive --service
  -> tools/masar/paras_masar.py            Python helper (pvcall and cli transports)
  -> restore (CLI and Python) back into the IOC, checked with pvget

    python3 tests/archive_retrieval_test.py <build-dir> <support.dbd>

PostgreSQL and Redis are started privately (tests/dblayer_test.py); a
backend whose server is not installed is skipped and reported.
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
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, '..', 'tools', 'masar'))
import dblayer_test  # noqa: E402  (private PostgreSQL / Redis servers)
import paras_masar   # noqa: E402

CA_PORT, PVA_TCP, PVA_UDP = 18664, 18675, 18676
SVC_TCP = 18685
CLIENT_ENV = dict(EPICS_PVA_ADDR_LIST='127.0.0.1:%d 127.0.0.1:%d' % (PVA_UDP, PVA_UDP + 100),
                  EPICS_PVA_AUTO_ADDR_LIST='NO', EPICS_PVA_BROADCAST_PORT=str(PVA_UDP),
                  EPICS_PVA_SERVER_PORT=str(PVA_TCP), EPICS_CA_ADDR_LIST='127.0.0.1', EPICS_CA_AUTO_ADDR_LIST='NO',
                  EPICS_CA_SERVER_PORT=str(CA_PORT), EPICS_CA_CONN_TMO='5')

DB = '''
record(ao, "RT:AO") { field(PREC, "3") }
record(waveform, "RT:WF") { field(FTVL, "DOUBLE") field(NELM, "8") }
record(stringout, "RT:SO") { field(VAL, "init") }
record(mbbo, "RT:MBBO") { field(ZRST, "Off") field(ONST, "Local") field(TWST, "Remote") }
record(bo, "RT:BO") { field(ZNAM, "Off") field(ONAM, "On") }
'''
PHASE_A = {'RT:AO': 1.25, 'RT:WF': [0.5, -1.0, 2.25, 1e-9, 3.0, 4.0, 5.5, 6.0], 'RT:SO': 'phase A',
           'RT:MBBO': 2, 'RT:BO': 1}
PHASE_B = {'RT:AO': 9.5, 'RT:WF': [9.0] * 8, 'RT:SO': 'phase B', 'RT:MBBO': 0, 'RT:BO': 0}

failures = []


def check(cond, what):
    if not cond:
        failures.append(what)
        print('  FAIL: ' + what)
    return cond


class Tools:
    def __init__(self, build):
        self.b = build
        self.env = dict(os.environ, **CLIENT_ENV)

    def path(self, name):
        return os.path.join(self.b, name)

    def run(self, argv, timeout=60, env=None):
        return subprocess.run(argv, env=env or self.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True, timeout=timeout)

    def put(self, pv, value, proto='pva'):
        vals = value if isinstance(value, list) else [value]
        tool = self.path('paras-caput' if proto == 'ca' else 'paras-pvput')
        r = self.run([tool, '-w', '3', pv] + [repr(v) if isinstance(v, float) else str(v) for v in vals])
        check(r.returncode == 0, 'put %s: %s' % (pv, r.stdout[-200:]))

    def get(self, pv):
        r = self.run([self.path('paras-pvget'), '-w', '3', '-j', pv])
        try:
            v = json.loads(r.stdout.split(None, 1)[1])['value']      # "PV {json}"
        except Exception:
            return None
        if isinstance(v, dict) and 'index' in v:
            return v['index']
        return v

    def archive(self, args, cfg=None, service=None, expect_ok=True):
        argv = [self.path('paras-archive')]
        argv += ['--config', cfg] if cfg else ['--service', service]
        r = self.run(argv + ['--json'] + args)
        if expect_ok:
            check(r.returncode == 0, 'paras-archive %s: %s' % (' '.join(args), r.stdout[-300:]))
        try:
            return json.loads(r.stdout)
        except ValueError:
            return {'raw': r.stdout}


def same(a, b):
    if isinstance(a, list):
        return isinstance(b, list) and len(a) == len(b) and all(abs(x - y) < 1e-12 for x, y in zip(a, b))
    if isinstance(a, float):
        return isinstance(b, (int, float)) and abs(a - b) < 1e-12
    return a == b


def value_of(sample):
    return paras_masar.sample_value(sample)


def start_ioc(server, db, dbd):
    env = dict(os.environ, EPICS_CA_SERVER_PORT=str(CA_PORT), EPICS_CA_REPEATER_PORT=str(CA_PORT + 1),
               EPICS_CAS_BEACON_ADDR_LIST='127.0.0.1', EPICS_PVA_SERVER_PORT=str(PVA_TCP),
               EPICS_PVA_BROADCAST_PORT=str(PVA_UDP))
    p = subprocess.Popen([server, db, dbd], env=env, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                         stderr=subprocess.STDOUT)
    time.sleep(1.0)
    return p


def stop(p, sig=signal.SIGTERM):
    if p is None or p.poll() is not None:
        return
    if p.stdin:
        try:
            p.stdin.close()
        except OSError:
            pass
    p.send_signal(sig)
    try:
        p.wait(timeout=15)
    except subprocess.TimeoutExpired:
        p.kill()
        p.wait()


def run_backend(tools, name, storage, scratch, dbd):
    print('backend %s' % name)
    cfg = os.path.join(scratch, 'archiver-%s.json' % name)
    storage = dict(storage, spool_directory=os.path.join(scratch, 'spool-' + name), flush_seconds=0.2)
    json.dump({'name': 'rt-' + name, 'storage': storage,
               'masar': {'service': 'RT:ARCHIVE',
                         'groups': {'machine': {'system': 'RT', 'description': 'the test machine',
                                                'pvs': sorted(PHASE_A)},
                                    'other': {'system': 'LEHIPA', 'pvs': ['RT:AO']}}},
               'pvs': ['RT:AO', 'RT:WF', 'RT:SO', 'RT:MBBO', {'name': 'RT:BO', 'protocol': 'ca'}]},
              open(cfg, 'w'))

    # Set phase A, archive it, record T1, then phase B.
    for pv, v in PHASE_A.items():
        tools.put(pv, v, 'ca' if pv == 'RT:BO' else 'pva')
    arch = subprocess.Popen([tools.path('paras-archiver'), '--config', cfg, '--status-seconds', '0'], env=tools.env,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    time.sleep(2.0)
    t1 = '%.6f' % time.time()
    time.sleep(1.0)
    for pv, v in PHASE_B.items():
        tools.put(pv, v, 'ca' if pv == 'RT:BO' else 'pva')
    time.sleep(1.5)
    stop(arch, signal.SIGINT)
    out = arch.stdout.read()
    check('stored' in out, '%s: archiver output: %s' % (name, out[-300:]))

    # CLI, direct: values at T1 are phase A, now phase B.
    res = tools.archive(['at', '--at', t1, '--group', 'machine'], cfg=cfg)
    got = {s['pv']: value_of(s) for s in res.get('samples', [])}
    check(all(same(PHASE_A[pv], got.get(pv)) for pv in PHASE_A), '%s: values at T1 %s' % (name, got))
    res = tools.archive(['at', 'RT:AO', 'RT:NEVER'], cfg=cfg)
    check(len(res.get('samples', [])) == 1 and value_of(res['samples'][0]) == 9.5 and res.get('missing') == ['RT:NEVER'],
          '%s: values now %s' % (name, res))
    hist = tools.archive(['history', 'RT:AO', '--values'], cfg=cfg)
    vals = [value_of(s) for s in hist.get('samples', [])]
    check(1.25 in vals and 9.5 in vals and vals.index(1.25) < vals.index(9.5), '%s: history %s' % (name, vals))
    wf = [s for s in tools.archive(['history', 'RT:WF', '--values'], cfg=cfg).get('samples', [])]
    check(any(s['kind'] == 'number' and s['array'] and same(PHASE_A['RT:WF'], value_of(s)) for s in wf),
          '%s: waveform in history' % name)
    pvs = tools.archive(['pvs', 'RT:*'], cfg=cfg).get('names', [])
    check(sorted(pvs) == sorted(PHASE_A), '%s: pvs %s' % (name, pvs))

    # Snapshot of the archive at T1; restore it into the IOC.
    saved = tools.archive(['snapshot', 'save', '--at', t1, '--group', 'machine', '--comment', 'phase A'], cfg=cfg)
    sid = saved.get('id', '')
    check(sid and saved['snapshot']['count'] == len(PHASE_A), '%s: snapshot save %s' % (name, saved))
    lst = tools.archive(['snapshot', 'list'], cfg=cfg).get('snapshots', [])
    check(any(s['id'] == sid and s['comment'] == 'phase A' for s in lst), '%s: snapshot list' % name)
    r = tools.run([tools.path('paras-archive'), '--config', cfg, 'restore', '--snapshot', sid])
    check(r.returncode == 2 and '--yes' in r.stdout, '%s: restore without --yes refused' % name)
    dry = tools.archive(['restore', '--snapshot', sid, '--dry-run'], cfg=cfg)
    check(all(x['outcome'] == 'checked' for x in dry.get('results', [])) and len(dry.get('results', [])) == len(PHASE_A),
          '%s: dry run %s' % (name, dry))
    check(same(9.5, tools.get('RT:AO')), '%s: dry run wrote nothing' % name)
    rest = tools.archive(['restore', '--snapshot', sid, '--yes'], cfg=cfg)
    check(all(x['outcome'] == 'written' for x in rest.get('results', [])), '%s: restore %s' % (name, rest))
    now = {pv: tools.get(pv) for pv in PHASE_A}
    check(all(same(PHASE_A[pv], now[pv]) for pv in PHASE_A), '%s: IOC after restore %s' % (name, now))

    # The service: pvcall (NTTable and JSON), CLI --service, Python helper.
    for pv, v in PHASE_B.items():
        tools.put(pv, v, 'ca' if pv == 'RT:BO' else 'pva')
    svc_env = dict(tools.env, EPICS_PVA_SERVER_PORT=str(SVC_TCP), EPICS_PVA_BROADCAST_PORT=str(PVA_UDP + 100),
                   EPICS_CA_SERVER_PORT=str(CA_PORT + 200), EPICS_CA_REPEATER_PORT=str(CA_PORT + 201))
    svc = subprocess.Popen([tools.path('paras-archive-service'), '--config', cfg], env=svc_env,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    try:
        time.sleep(1.5)
        check(svc.poll() is None, '%s: service running' % name)
        r = tools.run([tools.path('paras-pvcall'), '-w', '5', '-j', 'RT:ARCHIVE', 'function=retrieveSnapshot', 'id=' + sid])
        try:
            table = json.loads(r.stdout)
            cols = table['value']
            ok = sorted(cols['pv']) == sorted(PHASE_A) and 'labels' in table and cols['event'] == ['value'] * len(PHASE_A)
            ok = ok and abs(cols['number'][cols['pv'].index('RT:AO')] - 1.25) < 1e-12
        except Exception as e:
            ok = False
            table = r.stdout[-400:] + ' ' + str(e)
        check(ok, '%s: pvcall NTTable %s' % (name, str(table)[:400]))
        r = tools.run([tools.path('paras-pvcall'), '-w', '5', 'RT:ARCHIVE', 'function=nosuch'])
        check('unknown function' in r.stdout, '%s: pvcall error %s' % (name, r.stdout[-200:]))
        res = tools.archive(['snapshot', 'list'], service='RT:ARCHIVE')
        check(any(s['id'] == sid for s in res.get('snapshots', [])), '%s: CLI --service list' % name)
        res = tools.archive(['call', 'valuesAt', 'group=machine', 'at=' + t1], service='RT:ARCHIVE')
        got = {s['pv']: value_of(s) for s in res.get('samples', [])}
        check(all(same(PHASE_A[pv], got.get(pv)) for pv in PHASE_A), '%s: CLI --service valuesAt %s' % (name, got))

        # Python helper over the service (pvcall transport) and with the CLI transport.
        os.environ['PARAS_BIN'] = tools.b
        py = paras_masar.ArchiveClient(service='RT:ARCHIVE', transport='pvcall', env=CLIENT_ENV)
        check(py.list_groups().get('machine') == sorted(PHASE_A), '%s: python groups' % name)
        sid2 = py.save_snapshot(group='machine', at=t1, comment='from python')
        check(any(s['id'] == sid2 and s['comment'] == 'from python' for s in py.list_snapshots()),
              '%s: python save/list' % name)
        snap = py.retrieve_snapshot(sid2)
        check(len(snap['samples']) == len(PHASE_A) and snap['snapshot']['id'] == sid2, '%s: python retrieve' % name)
        cfgs = py.list_configs(system='RT')
        check([c['name'] for c in cfgs] == ['machine'] and cfgs[0]['description'] == 'the test machine' and
              cfgs[0]['count'] == len(PHASE_A), '%s: python configs %s' % (name, cfgs))
        check([s['id'] for s in py.list_snapshots(comment='from*')] == [sid2] and
              not py.list_snapshots(author='nobody') and
              len(py.list_snapshots(start=time.time() - 600)) == 2, '%s: snapshot filters' % name)
        report = py.restore(snap['samples'], dry_run=True)
        check(all(e['outcome'] == 'checked' for e in report) and same(9.5, tools.get('RT:AO')),
              '%s: python dry run' % name)
        report = py.restore(snap['samples'])
        check(all(e['outcome'] == 'written' for e in report), '%s: python restore %s' % (name, report))
        now = {pv: tools.get(pv) for pv in PHASE_A}
        check(all(same(PHASE_A[pv], now[pv]) for pv in PHASE_A), '%s: IOC after python restore %s' % (name, now))
        try:
            py.retrieve_snapshot('no-such-snapshot')
            check(False, '%s: python error for a missing snapshot' % name)
        except paras_masar.ArchiveError as e:
            check('no snapshot' in str(e), '%s: python error text %s' % (name, e))
        cli = paras_masar.ArchiveClient(config=cfg, env=CLIENT_ENV)
        hist = cli.history('RT:SO', values_only=True)
        check(['phase A', 'phase B'] == [h['value'] for h in hist if h['value'] in ('phase A', 'phase B')][:2],
              '%s: python cli history %s' % (name, [h['value'] for h in hist]))
    finally:
        stop(svc, signal.SIGINT)

    if name == 'chunks':
        run_chunks_extras(tools, cfg, scratch, t1)


def run_chunks_extras(tools, cfg, scratch, t1):
    """Runs (selected windows) and the NumPy reader, on the chunk store."""
    import numpy as np
    import paras_runs
    stage = os.path.join(scratch, 'chunks-sts')
    # Stored in the IOC's element type (PARAS waveform records are DOUBLE; float32 is in DBLayerTest).
    t, wf = paras_runs.read_waveforms([stage, os.path.join(scratch, 'chunks-mts')], 'RT:WF')
    check(wf.dtype == np.float64 and wf.shape[1] == 8 and len(t) >= 2 and
          any(np.allclose(row, PHASE_A['RT:WF']) for row in wf), 'chunks: RT:WF as f64 %s' % (wf.dtype,))
    start = '%.6f' % (float(t1) - 3600)
    end = '%.6f' % (time.time() + 10)
    out = tools.archive(['run', 'save', 'scan-01', '--start', start, '--end', end, '--group', 'machine',
                         '--comment', 'RFQ scan for the surrogate'], cfg=cfg)
    check(out.get('name') == 'scan-01' and out.get('events', 0) > 10, 'run save %s' % str(out)[:300])
    again = tools.run([tools.path('paras-archive'), '--config', cfg, 'run', 'save', 'scan-01', '--start', start,
                       '--end', end, '--group', 'machine'])
    check(again.returncode != 0 and 'exists' in again.stdout, 'run not replaced')
    other = os.path.join(scratch, 'nas', 'scan-02')
    out2 = tools.archive(['run', 'save', 'scan-02', '--start', start, '--end', end, 'RT:WF', '--to', other], cfg=cfg)
    check(os.path.isfile(os.path.join(other, 'run.json')) and out2.get('directory') == other, 'run --to %s' % out2)
    runs = tools.archive(['run', 'list'], cfg=cfg).get('runs', [])
    check(sorted(r['name'] for r in runs) == ['scan-01', 'scan-02'], 'run list %s' % [r.get('name') for r in runs])
    run = paras_runs.Run(out['directory'])
    t, wf = run.waveforms('RT:WF')
    check(isinstance(wf, np.memmap) and wf.shape[1] == 8 and len(t) >= 2 and
          any(np.allclose(row, PHASE_A['RT:WF']) for row in wf) and
          any(np.allclose(row, PHASE_B['RT:WF']) for row in wf), 'run waveforms %s' % (wf.shape,))
    ev = run.events('RT:AO')
    check([e['value'] for e in ev if e.get('event') == 'value'][:2] == [1.25, 9.5] or
          1.25 in [e.get('value') for e in ev], 'run events %s' % [e.get('value') for e in ev])
    check(run.manifest['comment'] == 'RFQ scan for the surrogate' and run.pvs() == sorted(PHASE_A),
          'run manifest')
    # A run is itself a chunk archive (one stage, partition none): paras-archive reads it.
    runcfg = os.path.join(scratch, 'run-scan-01.json')
    json.dump({'storage': {'type': 'chunks', 'stages': [{'directory': out['directory'], 'partition': 'none'}]},
               'pvs': ['X']}, open(runcfg, 'w'))
    res = tools.archive(['at', '--at', t1, 'RT:WF', 'RT:SO'], cfg=runcfg)
    got = {s['pv']: value_of(s) for s in res.get('samples', [])}
    check(same(PHASE_A['RT:WF'], got.get('RT:WF')) and got.get('RT:SO') == 'phase A', 'run as archive %s' % got)


def main():
    build, dbd = sys.argv[1], sys.argv[2]
    tools = Tools(build)
    scratch = tempfile.mkdtemp(prefix='paras-retrieval-')
    db = os.path.join(scratch, 'rt.db')
    open(db, 'w').write(DB)
    ioc = start_ioc(os.path.join(build, 'CAPVAServerDemo'), db, dbd)
    servers, ran, skipped = [], [], []
    try:
        backends = [('files', {'type': 'files', 'directory': os.path.join(scratch, 'files')}),
                    ('chunks', {'type': 'chunks', 'stages': [
                        {'name': 'sts', 'directory': os.path.join(scratch, 'chunks-sts'), 'partition': 'hour'},
                        {'name': 'mts', 'directory': os.path.join(scratch, 'chunks-mts'), 'partition': 'day',
                         'retention_days': 7}]})]
        pg = dblayer_test.Postgres(scratch)
        servers.append(pg)
        if pg.ok:
            backends.append(('postgresql', {'type': 'postgresql', 'uri': pg.uri(), 'table': 'rt_samples'}))
        else:
            skipped.append('postgresql: ' + pg.reason)
        rd = dblayer_test.Redis(scratch)
        servers.append(rd)
        if rd.ok:
            backends.append(('redis', {'type': 'redis', 'uri': rd.uri(), 'prefix': 'rt'}))
        else:
            skipped.append('redis: ' + rd.reason)
        for name, storage in backends:
            before = len(failures)
            run_backend(tools, name, storage, scratch, dbd)
            ran.append(name + ('' if len(failures) == before else ' (FAILED)'))
        # migrate: the files archive (source) into each database (target), events and snapshots.
        src = os.path.join(scratch, 'archiver-files.json')
        for name, storage in [b for b in backends if b[0] not in ('files', 'chunks')]:
            target = os.path.join(scratch, 'migrate-%s.json' % name)
            st = dict(storage)
            if 'table' in st:
                st['table'] = 'migrated'
            if 'prefix' in st:
                st['prefix'] = 'migrated'
            json.dump({'storage': st, 'pvs': ['X']}, open(target, 'w'))
            res = tools.archive(['migrate', '--to', target], cfg=src)
            want = tools.archive(['history', 'RT:AO', '--limit', '0'], cfg=src).get('samples', [])
            got = tools.archive(['history', 'RT:AO', '--limit', '0'], cfg=target).get('samples', [])
            snaps = tools.archive(['snapshot', 'list'], cfg=target).get('snapshots', [])
            ok = res.get('events', 0) > 0 and res.get('snapshots') == 2 and len(snaps) == 2
            ok = ok and [(s['time'], s['value']) for s in want] == [(s['time'], s['value']) for s in got]
            if check(ok, 'migrate files -> %s: %s, %d/%d events' % (name, res, len(got), len(want))):
                ran.append('migrate files->' + name)
    finally:
        stop(ioc)
        for s in servers:
            s.stop()
        shutil.rmtree(scratch, ignore_errors=True)
    print('archive retrieval test: %s (backends: %s%s)' % ('FAIL' if failures else 'PASS', ', '.join(ran),
          ''.join('; skipped ' + s for s in skipped)))
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
