#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""Inspect one waveform stream of a PARAS hybrid archive (HDF5 appendable-v3).

    tools/paras_waveform_inspect.py FILE                      # list the streams
    tools/paras_waveform_inspect.py FILE BPM:01:WAVEFORM      # check every length of a PV
    tools/paras_waveform_inspect.py FILE BPM:01:WAVEFORM --length 2048 --row -1

Reports rows, committed rows, sequence continuity, the time-stamp spacing and
the monitor/scan split, and prints one row's statistics (--row, default last).
In mode "both" a scan of an unchanged PV carries the same IOC time stamp as
the monitor update before it, so equal neighbouring time stamps are normal.
"""
import argparse
import sys

try:
    import h5py
    import numpy as np
except ImportError:
    print('ERROR: needs h5py and numpy (python3 -m pip install h5py numpy)')
    sys.exit(2)


def encode(pv):
    # The archiver's encoding of a PV name: keep A-Z a-z 0-9 _ -, %XX the rest.
    keep = set(b'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-')
    return ''.join(chr(c) if c in keep else '%%%02X' % c for c in pv.encode()) or 'unnamed'


# One stream (a PV at one waveform length): row counts, commit flags,
# sequence gaps, time spacing, and statistics of one row.
def inspect(name, g, row):
    n = g['samples'].shape[0]
    commit = g['commit'][:n]
    committed = int(np.argmin(commit == 1)) if (commit != 1).any() else n
    seq = g['sequence'][:committed]
    ts = g['timestamp_ns'][:committed]
    acq = g['acquisition'][:committed]
    print(f'{name}: {n} rows, {committed} committed, {g["samples"].shape[1]} points')
    if committed == 0:
        return
    print('  sequence           :', int(seq[0]), '..', int(seq[-1]),
          '(continuous)' if np.all(np.diff(seq) == 1) else '(GAPS)')
    if committed > 1:
        d = np.diff(ts) / 1e6
        print('  time step ms       : min %.3f  median %.3f  p95 %.3f  max %.3f'
              % tuple(np.percentile(d, [0, 50, 95, 100])))
        print('  equal time stamps  :', int(np.sum(d == 0)), '  backwards:', int(np.sum(d < 0)))
    print('  monitor / scan rows:', int(np.sum(acq == 0)), '/', int(np.sum(acq == 1)))
    r = row if row >= 0 else committed + row
    if 0 <= r < committed:
        x = g['samples'][r, :]
        print(f'  row {r}: min {x.min():.6g}  max {x.max():.6g}  mean {x.mean():.6g}  std {x.std():.6g}')


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('file')
    p.add_argument('pv', nargs='?')
    p.add_argument('--length', type=int)
    p.add_argument('--row', type=int, default=-1)
    a = p.parse_args()
    with h5py.File(a.file, 'r') as f:
        root = f.get('waveforms')
        if root is None:
            print('no /waveforms group: not a PARAS hybrid archive'); return 1
        if not a.pv:
            for pv, grp in root.items():
                for length, g in grp.items():
                    print(f'/waveforms/{pv}/{length}  rows={g["samples"].shape[0]}')
            return 0
        grp = root.get(encode(a.pv))
        if grp is None:
            print('PV not in the archive:', a.pv, '(stored as', encode(a.pv) + ')'); return 1
        lengths = [f'length_{a.length}'] if a.length else list(grp.keys())
        for length in lengths:
            if length not in grp:
                print('no stream', length); return 1
            inspect(f'/waveforms/{encode(a.pv)}/{length}', grp[length], a.row)
    return 0


if __name__ == '__main__':
    sys.exit(main())
