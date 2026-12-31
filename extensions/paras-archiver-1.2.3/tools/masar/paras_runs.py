#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
paras_runs: read PARAS archive runs and chunk stages with NumPy, for ML.

A run (`paras-archive run save ...`) and every stage of a "chunks" archive
store waveforms as raw little-endian arrays, one file per PV, partition and
shape, so NumPy reads them without conversion (memory-mapped: a run larger
than RAM is fine):

    from paras_runs import Run
    run = Run("/data/paras/runs/rfq-scan-17")
    print(run.manifest["comment"], run.pvs())
    t, wf = run.waveforms("LLRF:CAV1:PICKUP_WF")   # t: int64 ns (N,), wf: (N, 4096) float32 memmap
    alarms = run.alarms("LLRF:CAV1:PICKUP_WF")     # structured array: t, n, sev, stat, flags
    events = run.events("LLRF:CAV1:AMP")          # scalars/strings/enums: list of dicts

    # directly from the archive's stages (the last 7 days), any time window:
    from paras_runs import read_waveforms
    t, wf = read_waveforms(["/dev/shm/paras-sts", "/data/paras-mts"], "LLRF:CAV1:PICKUP_WF",
                           start="2026-12-06T08:00:00Z", end="2026-12-06T08:05:00Z")

File format (ArchiverApp/src/DBLayer/Chunks/DBChunks.cpp):
    pv/<PV>/<part>.<etype>x<n>.dat   N x n elements of <etype> (f64 f32 i64 i32 i16 i8 u64 u32 u16 u8)
    pv/<PV>/<part>.<etype>x<n>.idx   N x 16 bytes: int64 t_ns, uint32 count, int8 severity (-1: none),
                                     uint8 status, uint8 flags (1 scan, 2 IOC time, 4 scalar), uint8 pad
    pv/<PV>/<part>.jsonl             other events, one archive document per line
Only records present in both files count (the index commits a record).
"""
import datetime
import json
import os
import re

import numpy as np

__all__ = ["Run", "read_waveforms", "read_events", "INDEX_DTYPE", "ELEMENT_DTYPES"]

INDEX_DTYPE = np.dtype([("t", "<i8"), ("n", "<u4"), ("sev", "i1"), ("stat", "u1"), ("flags", "u1"), ("pad", "u1")])
ELEMENT_DTYPES = {"f64": "<f8", "f32": "<f4", "i64": "<i8", "i32": "<i4", "i16": "<i2", "i8": "i1",
                  "u64": "<u8", "u32": "<u4", "u16": "<u2", "u8": "u1"}
_SHAPE = re.compile(r"^(?P<part>[^.]+)\.(?P<etype>[a-z]\d+)x(?P<n>\d+)\.dat$")


# The same %XX encoding of PV names as the chunks store uses for its
# directories (DBChunks.cpp encodeName).
def encode_name(pv):
    """PV name -> directory name (letters, digits, : _ - and inner . kept; others %XX)."""
    out = []
    for i, ch in enumerate(pv.encode()):
        c = chr(ch)
        if c.isalnum() and ch < 128 or c in ":_-" or (c == "." and i > 0):
            out.append(c)
        else:
            out.append("%%%02X" % ch)
    return "".join(out)


def decode_name(name):
    return re.sub(r"%([0-9A-Fa-f]{2})", lambda m: chr(int(m.group(1), 16)), name)


# A time given as ISO text, seconds, or a datetime -> int nanoseconds
# since 1970, the unit of the index files.
def to_ns(t):
    """ISO 8601 text, datetime, seconds (float) or ns (int > 1e15) -> int ns since 1970 UTC."""
    if t is None:
        return None
    if isinstance(t, (int, np.integer)) and abs(int(t)) > 10 ** 15:
        return int(t)
    if isinstance(t, (int, float)):
        return int(round(t * 1e9))
    if isinstance(t, str):
        t = datetime.datetime.fromisoformat(t.replace("Z", "+00:00"))
    if t.tzinfo is None:
        t = t.replace(tzinfo=datetime.timezone.utc)
    delta = t - datetime.datetime(1970, 1, 1, tzinfo=datetime.timezone.utc)
    return (delta.days * 86400 + delta.seconds) * 10 ** 9 + delta.microseconds * 1000


def _shape_files(pv_dir):
    """[(part, etype, n, base)] of a PV directory, sorted by partition."""
    out = []
    if not os.path.isdir(pv_dir):
        return out
    for f in sorted(os.listdir(pv_dir)):
        m = _SHAPE.match(f)
        if m and m.group("etype") in ELEMENT_DTYPES:
            out.append((m.group("part"), m.group("etype"), int(m.group("n")), os.path.join(pv_dir, f[:-4])))
    return out


# np.memmap maps the file instead of reading it: the array uses no memory
# until its elements are touched, so files larger than RAM work.
def _read_shape(base, etype, n):
    """(index records, data memmap (N, n)) of one shape file pair; only committed records."""
    idx = np.fromfile(base + ".idx", dtype=INDEX_DTYPE)
    itemsize = np.dtype(ELEMENT_DTYPES[etype]).itemsize
    records = min(len(idx), os.path.getsize(base + ".dat") // (n * itemsize))
    idx = idx[:records]
    if records == 0:
        return idx, np.zeros((0, n), dtype=ELEMENT_DTYPES[etype])
    data = np.memmap(base + ".dat", dtype=ELEMENT_DTYPES[etype], mode="r", shape=(records, n))
    return idx, data


# Gathers a PV's waveforms of its most common length from every stage and
# partition, keeps those in [start, end], orders them by time and drops
# rows present twice (during a stage move a row can be in both stages).
def read_waveforms(stage_dirs, pv, start=None, end=None, dtype=None):
    """Waveforms of `pv` in [start, end] from one or more stage directories (or runs).

    Returns (t, data): t int64 ns sorted, data (N, n). With one file and no
    window, data is a memory map (no copy); otherwise the selected rows are
    copied. Waveforms of a length other than the most common are left out
    (see `shapes()` to read them).
    """
    if isinstance(stage_dirs, str):
        stage_dirs = [stage_dirs]
    t0, t1 = to_ns(start), to_ns(end)
    pieces = []
    for d in stage_dirs:
        pieces += _shape_files(os.path.join(d, "pv", encode_name(pv)), )
    if not pieces:
        return np.zeros(0, dtype="<i8"), np.zeros((0, 0))
    lengths = {}
    for p in pieces:
        lengths[p[2]] = lengths.get(p[2], 0) + 1
    n = max(lengths, key=lengths.get)
    times, blocks = [], []
    for part, etype, length, base in pieces:
        if length != n:
            continue
        idx, data = _read_shape(base, etype, length)
        sel = np.ones(len(idx), dtype=bool)
        if t0 is not None:
            sel &= idx["t"] >= t0
        if t1 is not None:
            sel &= idx["t"] <= t1
        if len(pieces) == 1 and sel.all() and dtype is None:
            return idx["t"].copy(), data
        times.append(idx["t"][sel])
        blocks.append(np.asarray(data[sel], dtype=dtype or data.dtype))
    t = np.concatenate(times) if times else np.zeros(0, dtype="<i8")
    data = np.concatenate(blocks) if blocks else np.zeros((0, n))
    order = np.argsort(t, kind="stable")
    t, data = t[order], data[order]
    if len(t):                                     # rows present twice during a stage move
        keep = np.ones(len(t), dtype=bool)
        keep[1:] = t[1:] != t[:-1]
        t, data = t[keep], data[keep]
    return t, data


def read_events(stage_dirs, pv, start=None, end=None):
    """Non-waveform events (scalars, strings, enums, connection events) as dicts, sorted by time.

    Each dict is an archive document plus "t_ns" (int ns)."""
    if isinstance(stage_dirs, str):
        stage_dirs = [stage_dirs]
    t0, t1 = to_ns(start), to_ns(end)
    out = []
    for d in stage_dirs:
        pv_dir = os.path.join(d, "pv", encode_name(pv))
        if not os.path.isdir(pv_dir):
            continue
        for f in sorted(os.listdir(pv_dir)):
            if not f.endswith(".jsonl") or f.count(".") != 1:
                continue
            with open(os.path.join(pv_dir, f)) as fh:
                for line in fh:
                    try:
                        doc = json.loads(line)
                    except ValueError:
                        continue
                    ms = int(doc["t"]["$date"]["$numberLong"])
                    ns = (ms // 1000) * 10 ** 9 + int(doc.get("nsec", (ms % 1000) * 10 ** 6))
                    if (t0 is None or ns >= t0) and (t1 is None or ns <= t1):
                        doc["t_ns"] = ns
                        out.append(doc)
    out.sort(key=lambda d: d["t_ns"])
    return out


class Run:
    """A selected run (`paras-archive run save`)."""

    def __init__(self, path):
        self.path = path
        with open(os.path.join(path, "run.json")) as fh:
            self.manifest = json.load(fh)

    def pvs(self):
        return sorted(self.manifest.get("pvs", {}))

    def waveforms(self, pv, start=None, end=None, dtype=None):
        """(t ns, data (N, n)) of a PV; a memory map when the whole run is read."""
        return read_waveforms([self.path], pv, start, end, dtype)

    def alarms(self, pv):
        """Index records of a PV's waveforms: t, n, sev (-1: none), stat, flags."""
        out = [_read_shape(base, etype, n)[0] for _, etype, n, base in
               _shape_files(os.path.join(self.path, "pv", encode_name(pv)))]
        return np.concatenate(out) if out else np.zeros(0, dtype=INDEX_DTYPE)

    def events(self, pv, start=None, end=None):
        return read_events([self.path], pv, start, end)

    def shapes(self, pv):
        """[(etype, n, records)] of a PV's waveform files."""
        return [(etype, n, len(_read_shape(base, etype, n)[0])) for _, etype, n, base in
                _shape_files(os.path.join(self.path, "pv", encode_name(pv)))]


if __name__ == "__main__":
    import sys
    for path in sys.argv[1:]:
        run = Run(path)
        print("%s: %s .. %s  %s" % (run.manifest["name"], run.manifest["start"], run.manifest["end"],
                                    run.manifest.get("comment", "")))
        for pv in run.pvs():
            t, wf = run.waveforms(pv)
            ev = run.events(pv)
            print("  %-32s waveforms %s %s  events %d" % (pv, wf.shape, wf.dtype, len(ev)))
