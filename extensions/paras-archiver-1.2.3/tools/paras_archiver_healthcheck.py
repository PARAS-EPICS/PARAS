#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""PARAS Archiver health check: MongoDB, HDF5 appendable-v3, spool and disk."""
import argparse
import json
import shutil
import subprocess
import sys
from pathlib import Path

try:
    import h5py
except ImportError:
    print('ERROR: h5py is required (python3 -m pip install h5py)')
    sys.exit(2)


# Print one check as PASS, WARN or FAIL; a warning does not fail the run.
def report(name, ok, detail, warning=False):
    status = 'WARN' if warning else ('PASS' if ok else 'FAIL')
    print(f'[{status}] {name}: {detail}')
    return bool(ok or warning)


# Asks MongoDB through its shell (mongosh) with a small JavaScript query,
# so the check needs no Python MongoDB driver.
def mongo_query(args):
    js = r'''const c = db.getCollection(%s);
const ping = db.runCommand({ping: 1});
print(JSON.stringify({
  ping: ping.ok,
  documents: c.countDocuments({}),
  events: c.aggregate([{$group: {_id: "$event", count: {$sum: 1}}}]).toArray(),
  valuePVs: c.distinct("meta.pv", {event: "value"}).length,
  waveformReferences: c.countDocuments({waveform: {$exists: true}}),
  waveformArrays: c.countDocuments({"value.1": {$exists: true}, "value.0": {$type: "number"}})
}));''' % json.dumps(args.collection)
    cmd = ['mongosh', args.uri.rstrip('/') + '/' + args.database, '--quiet', '--eval', js]
    p = subprocess.run(cmd, text=True, capture_output=True, timeout=25)
    if p.returncode:
        raise RuntimeError((p.stderr or p.stdout).strip())
    lines = [x.strip() for x in p.stdout.splitlines() if x.strip().startswith('{')]
    if not lines:
        raise RuntimeError('mongosh did not return JSON: ' + p.stdout[:400])
    return json.loads(lines[-1])


def check_mongo(args):
    print('\nMongoDB')
    try:
        d = mongo_query(args)
        ok = report('MongoDB ping', d.get('ping') == 1, f"ping={d.get('ping')}")
        print('  Documents:', d.get('documents'))
        print('  Event counts:', d.get('events'))
        print('  PVs with value events:', d.get('valuePVs'))
        print('  Waveform references (samples in HDF5):', d.get('waveformReferences'))
        args.references = d.get('waveformReferences') or 0
        ok &= report('No numeric waveform arrays stored in MongoDB', d.get('waveformArrays') == 0,
                     f"found {d.get('waveformArrays')}")
        return ok
    except Exception as e:
        return report('MongoDB query', False, str(e))


# Opens the waveform file read-only and checks each stream: every row
# committed (commit == 1), sequence numbers without gaps.
def check_hdf5(args):
    print('\nHDF5 appendable-v3')
    path = Path(args.hdf5)
    if not path.is_file():
        return report('HDF5 file', False, f'not found: {path}')
    report('HDF5 file', True, f'{path} ({path.stat().st_size} bytes)')
    required = ('acquisition', 'commit', 'event_id', 'sample_count', 'samples', 'sequence', 'timestamp_ns')
    all_ok = True
    groups = 0
    total_committed = 0
    try:
        with h5py.File(path, 'r') as h5:
            if 'waveforms' not in h5:
                return report('Waveforms root', False, 'missing /waveforms')
            for pv, pv_group in h5['waveforms'].items():
                for length, group in pv_group.items():
                    if not isinstance(group, h5py.Group):
                        continue
                    groups += 1
                    label = f'{pv}/{length}'
                    missing = [n for n in required if n not in group]
                    if missing:
                        all_ok &= report(label, False, f'missing datasets: {missing}')
                        continue
                    extents = {n: group[n].shape[0] for n in required}
                    equal = len(set(extents.values())) == 1
                    common = min(extents.values())
                    commits = group['commit'][:common]
                    seq = group['sequence'][:common]
                    counts = group['sample_count'][:common]
                    samples = group['samples']
                    prefix = 0
                    for marker in commits:
                        if int(marker) != 1:
                            break
                        prefix += 1
                    commit_ok = prefix == common
                    sequence_ok = True
                    if prefix > 1:
                        sequence_ok = all(int(seq[i]) == int(seq[0]) + i for i in range(prefix))
                    counts_ok = all(0 <= int(n) <= samples.shape[1] for n in counts[:prefix])
                    total_committed += prefix
                    ok = equal and commit_ok and sequence_ok and counts_ok
                    detail = (f'extents={extents}; committed_prefix={prefix}; '
                              f'samples_shape={samples.shape}; sequence_contiguous={sequence_ok}; '
                              f'sample_counts_valid={counts_ok}')
                    all_ok &= report(label, ok, detail)
            all_ok &= report('HDF5 waveform groups', groups > 0, f'{groups} group(s)')
        print('  Total committed rows:', total_committed)
        refs = getattr(args, 'references', None)
        if refs is not None and refs < total_committed:
            # Rows whose MongoDB reference is still in the spool, or was lost.
            report('References for HDF5 rows', True,
                   f'{total_committed - refs} committed row(s) have no MongoDB reference yet', warning=True)
        return all_ok
    except Exception as e:
        return report('HDF5 read', False, str(e))


# Spool files mean the database refused writes: a few are normal after a
# short outage, a growing number is not.
def check_spool(args):
    print('\nSpool and filesystem')
    spool = Path(args.spool)
    if not spool.is_dir():
        ok = report('Spool directory', False, f'not found: {spool}')
    else:
        files = [p for p in spool.rglob('*') if p.is_file()]
        ok = report('Spool directory', True, f'{len(files)} file(s): {spool}')
        for p in files[:10]:
            print(f'  {p} ({p.stat().st_size} bytes)')
        if len(files) > 10:
            print(f'  ... and {len(files)-10} more')
    base = Path(args.hdf5).parent
    usage = shutil.disk_usage(base if base.exists() else Path.cwd())
    free_pct = 100.0 * usage.free / usage.total if usage.total else 0
    ok &= report('Disk free space', free_pct >= args.min_free_percent,
                 f'{usage.free / (1024**3):.2f} GiB free ({free_pct:.1f}%), '
                 f'minimum {args.min_free_percent:.1f}%')
    return ok


def main():
    p = argparse.ArgumentParser(description='PARAS Archiver health check')
    p.add_argument('--uri', default='mongodb://localhost:27017')
    p.add_argument('--database', default='paras_archive')
    p.add_argument('--collection', default='samples')
    p.add_argument('--hdf5', default='/var/lib/paras-archiver/waveforms.h5')
    p.add_argument('--spool', default='/var/lib/paras-archiver/spool')
    p.add_argument('--min-free-percent', type=float, default=10.0)
    a = p.parse_args()
    print('PARAS Archiver Health Check')
    print('===========================')
    print(f'MongoDB: {a.uri}/{a.database}.{a.collection}')
    print(f'HDF5:    {a.hdf5}')
    print(f'Spool:   {a.spool}')
    checks = [check_mongo(a), check_hdf5(a), check_spool(a)]
    print('\nOverall:', 'CHECKS PASSED' if all(checks) else 'ISSUES FOUND')
    return 0 if all(checks) else 1


if __name__ == '__main__':
    sys.exit(main())
