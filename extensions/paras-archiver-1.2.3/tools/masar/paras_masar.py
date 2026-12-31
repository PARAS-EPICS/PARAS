#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
paras_masar: the PARAS archive for Python MASAR / snapshot tools.

Pulls archived data (any PARAS DBLayer backend: PostgreSQL, Redis, MongoDB,
files, hybrid HDF5) and applies it to PVs. The database is never opened
from Python: the archive is reached through

  1. the archive service (paras-archive-service) over pvAccess RPC:
       - with p4p, when it is installed            (transport "p4p")
       - else with the PARAS tool paras-pvcall     (transport "pvcall")
  2. or, without a service, the paras-archive CLI on this machine with the
     archiver's configuration file                 (transport "cli")

and values are written with p4p when installed, otherwise with the PARAS
tools paras-pvput / paras-caput. Only the Python standard library is needed.

    from paras_masar import ArchiveClient
    archive = ArchiveClient(service="PARAS:ARCHIVE")          # or config="archiver.json"
    archive.list_groups()                                      # {"RFQ": ["RFQ:LLRF:AMP", ...]}
    snap_id = archive.save_snapshot(group="RFQ", comment="before tuning")
    snap = archive.retrieve_snapshot(snap_id)                  # {"snapshot": {...}, "samples": [...], ...}
    old = archive.values_at(group="RFQ", at="2026-12-06T08:00:00Z")
    report = archive.restore(snap["samples"], dry_run=True)    # check first
    report = archive.restore(snap["samples"])                  # then write

A sample is a dict (the service's JSON row):
    {"pv", "time", "secondsPastEpoch", "nanoseconds", "event", "acquisition",
     "protocol", "kind": "number"|"string"|"enum"|"none", "array", "count",
     "value": 1.5 | [..] | "text" | {"index": 1, "choice": "On"} | None,
     "severity", "status", "message", "type", "structure"}

Command line (a quick look without a GUI):
    python3 paras_masar.py --service PARAS:ARCHIVE groups
    python3 paras_masar.py --service PARAS:ARCHIVE snapshots
    python3 paras_masar.py --config archiver.json at --group RFQ --at now-1h
    python3 paras_masar.py --service PARAS:ARCHIVE restore --snapshot ID [--dry-run]
"""
import json
import os
import shutil
import subprocess

__all__ = ["ArchiveClient", "ArchiveError", "sample_value"]


class ArchiveError(RuntimeError):
    """A retrieval or restore request failed (message from the service or tool)."""


def _find_tool(name, hint=None):
    """A PARAS tool: the given path, PARAS_BIN, this TOP's bin/LINUX, or PATH."""
    if hint:
        return hint
    top_bin = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "bin", "LINUX")
    for d in filter(None, [os.environ.get("PARAS_BIN"), top_bin]):
        p = os.path.join(d, name)
        if os.access(p, os.X_OK):
            return p
    return shutil.which(name) or name


# The value of one archived sample in Python form (number, list, string,
# or the enum index), as it would be written back to the PV.
def sample_value(sample):
    """The value of a sample as Python: float, list of floats, str, list of str, or enum index."""
    v = sample.get("value")
    if sample.get("kind") == "enum" and isinstance(v, dict):
        return v.get("index")
    if sample.get("kind") == "number":
        if isinstance(v, list):
            return [float("nan") if x is None else float(x) for x in v]
        return float("nan") if v is None else float(v)
    return v


# All calls go through call(); the transport (p4p, pvcall or the CLI) is
# chosen once in __init__, so the methods below work the same everywhere.
class ArchiveClient:
    """Retrieval and restore for MASAR-style tools. See the module documentation."""

    FUNCTIONS = ("listPVs", "listGroups", "history", "valuesAt", "saveSnapshot", "listSnapshots",
                 "retrieveSnapshot", "info")

    def __init__(self, service=None, config=None, transport=None, timeout=10.0, env=None,
                 archive_tool=None, pvcall_tool=None, pvput_tool=None, caput_tool=None):
        if bool(service) == bool(config):
            raise ValueError("give either service= (paras-archive-service) or config= (archiver JSON)")
        self.service = service
        self.config = config
        self.timeout = float(timeout)
        self.env = dict(os.environ, **(env or {}))
        self.archive_tool = _find_tool("paras-archive", archive_tool)
        self.pvcall_tool = _find_tool("paras-pvcall", pvcall_tool)
        self.pvput_tool = _find_tool("paras-pvput", pvput_tool)
        self.caput_tool = _find_tool("paras-caput", caput_tool)
        self._p4p = None
        if transport is None:
            transport = "cli" if config else ("p4p" if self._load_p4p() else "pvcall")
        if transport not in ("p4p", "pvcall", "cli"):
            raise ValueError("transport must be p4p, pvcall or cli")
        if transport == "p4p" and not self._load_p4p():
            raise ArchiveError("transport p4p: the p4p module is not installed")
        if transport != "cli" and not service:
            raise ValueError("transport %s needs service=" % transport)
        self.transport = transport

    # ---- transport ---------------------------------------------------------------------
    def _load_p4p(self):
        if self._p4p is None:
            try:
                from p4p.client.thread import Context  # noqa: F401
                self._p4p = Context("pva")
            except Exception:
                self._p4p = False
        return self._p4p

    def _run(self, argv):
        try:
            r = subprocess.run(argv, env=self.env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                               timeout=self.timeout + 30)
        except FileNotFoundError:
            raise ArchiveError("%s not found (set PARAS_BIN or put the PARAS tools on PATH)" % argv[0])
        except subprocess.TimeoutExpired:
            raise ArchiveError("%s: no answer within %g s" % (argv[0], self.timeout + 30))
        return r

    # One retrieval function with its arguments; the reply is the JSON result
    # (format=json) as Python objects.
    def call(self, function, **args):
        """Any retrieval function; returns the result dict (resultJson)."""
        args = {k: ("true" if v is True else str(v)) for k, v in args.items() if v is not None and v is not False}
        if self.transport == "cli":
            argv = [self.archive_tool, "--config", self.config, "--json", "call", function]
            argv += ["%s=%s" % kv for kv in args.items()]
            r = self._run(argv)
            if r.returncode != 0:
                raise ArchiveError((r.stderr or r.stdout).strip().replace("paras-archive: ", ""))
            return json.loads(r.stdout)
        if self.transport == "p4p":
            from p4p.nt import NTURI
            uri = NTURI([(k, "s") for k in ["function", "format"] + list(args)])
            request = uri.wrap(self.service, kws=dict(args, function=function, format="json"), scheme="pva")
            try:
                reply = self._p4p.rpc(self.service, request, timeout=self.timeout)
            except Exception as e:
                raise ArchiveError(str(e))
            return json.loads(reply if isinstance(reply, str) else reply["value"])
        argv = [self.pvcall_tool, "-w", str(self.timeout), "-j", self.service, "function=" + function, "format=json"]
        argv += ["%s=%s" % kv for kv in args.items()]
        r = self._run(argv)
        out = r.stdout.strip()
        if r.returncode != 0 or not out.startswith("{"):
            raise ArchiveError(out.split("***", 1)[-1].strip() or r.stderr.strip())
        return json.loads(json.loads(out)["value"])

    # ---- retrieval ---------------------------------------------------------------------
    def info(self):
        return self.call("info")["text"]

    def list_pvs(self, pattern="*"):
        return self.call("listPVs", pattern=pattern)["names"]

    def list_groups(self):
        """MASAR configurations: {group: [pv, ...]}."""
        return self.call("listGroups")["groups"]

    def list_configs(self, system=None, pattern=None):
        """MASAR configurations with system and description: [{"name", "system", "description", "count"}]."""
        return self.call("listGroups", system=system, pattern=pattern)["configs"]

    def history(self, pv, start=None, end=None, limit=1000, values_only=False):
        return self.call("history", pv=pv, start=start, end=end, limit=limit, values=values_only)["samples"]

    @staticmethod
    def _pvs(pvs):
        return ",".join(pvs) if isinstance(pvs, (list, tuple)) else pvs

    def values_at(self, pvs=None, group=None, at=None):
        """The last archived value of each PV at `at` (default now): {"samples": [...], "missing": [...]}."""
        return self.call("valuesAt", pvs=self._pvs(pvs), group=group, at=at)

    def save_snapshot(self, pvs=None, group=None, at=None, name=None, comment=None, author=None):
        """Store the archived values at `at` as a snapshot; returns its id."""
        author = author or os.environ.get("USER")
        return self.call("saveSnapshot", pvs=self._pvs(pvs), group=group, at=at, name=name, comment=comment,
                         author=author)["id"]

    def list_snapshots(self, name=None, comment=None, author=None, start=None, end=None):
        """Snapshots, newest first; comment/author are globs (* ?), start/end bound the save time."""
        return self.call("listSnapshots", name=name, comment=comment, author=author, start=start,
                         end=end)["snapshots"]

    def retrieve_snapshot(self, snapshot_id):
        return self.call("retrieveSnapshot", id=snapshot_id)

    # ---- restore (apply to PVs) ------------------------------------------------------------
    # Write archived values back to their PVs. dry_run lists what would be
    # written without writing: check it before touching a running machine.
    def restore(self, samples, dry_run=False, protocol=None):
        """Write archived values back to their PVs.

        Returns one dict per sample: {"pv", "outcome": "written"|"checked"|"skipped"|"failed", "message"}.
        Connection events and structure-only values are skipped. With dry_run nothing is written.
        """
        report = []
        for s in samples:
            entry = {"pv": s.get("pv"), "outcome": "failed", "message": ""}
            report.append(entry)
            if s.get("event") != "value" or s.get("kind") == "none":
                entry.update(outcome="skipped", message="no value to restore (%s)" % s.get("event"))
                continue
            value = sample_value(s)
            if isinstance(value, list) and not value:
                entry.update(outcome="skipped", message="empty array")
                continue
            proto = protocol or s.get("protocol") or "pva"
            if dry_run:
                entry.update(outcome="checked", message="dry run: would write %s" % json.dumps(s.get("value"))[:80])
                continue
            try:
                self._put(s["pv"], value, proto)
                entry.update(outcome="written")
            except ArchiveError as e:
                entry["message"] = str(e)
        return report

    def restore_snapshot(self, snapshot_id, dry_run=False, protocol=None):
        snap = self.retrieve_snapshot(snapshot_id)
        return self.restore(snap["samples"], dry_run=dry_run, protocol=protocol)

    def _put(self, pv, value, proto):
        if self._p4p and proto == "pva":
            try:
                self._p4p.put(pv, value, timeout=self.timeout, wait=True)
                return
            except Exception as e:
                raise ArchiveError(str(e))
        tool = self.caput_tool if proto == "ca" else self.pvput_tool
        values = value if isinstance(value, list) else [value]
        argv = [tool, "-w", str(self.timeout), pv] + [("%.17g" % v) if isinstance(v, float) else str(v) for v in values]
        r = self._run(argv)
        if r.returncode != 0 or "***" in r.stdout:
            raise ArchiveError((r.stdout.split("***", 1)[-1] if "***" in r.stdout else r.stderr).strip())


def _main():
    import argparse
    p = argparse.ArgumentParser(description="PARAS archive: retrieval, MASAR snapshots, restore")
    src = p.add_mutually_exclusive_group(required=True)
    src.add_argument("--service", help="paras-archive-service channel (e.g. PARAS:ARCHIVE)")
    src.add_argument("--config", help="archiver configuration (uses the paras-archive CLI)")
    p.add_argument("--transport", choices=("p4p", "pvcall", "cli"))
    sub = p.add_subparsers(dest="cmd", required=True)
    sub.add_parser("groups")
    sub.add_parser("snapshots")
    a = sub.add_parser("at")
    a.add_argument("pvs", nargs="*")
    a.add_argument("--group")
    a.add_argument("--at")
    sv = sub.add_parser("save")
    sv.add_argument("pvs", nargs="*")
    sv.add_argument("--group")
    sv.add_argument("--at")
    sv.add_argument("--comment")
    sh = sub.add_parser("show")
    sh.add_argument("id")
    r = sub.add_parser("restore")
    r.add_argument("--snapshot", required=True)
    r.add_argument("--dry-run", action="store_true")
    args = p.parse_args()
    archive = ArchiveClient(service=args.service, config=args.config, transport=args.transport)
    if args.cmd == "groups":
        print(json.dumps(archive.list_groups(), indent=1))
    elif args.cmd == "snapshots":
        for s in archive.list_snapshots():
            print("%-26s %-12s at %s  %d PVs  %s" % (s["id"], s["name"], s["at"], s["count"], s["comment"]))
    elif args.cmd == "at":
        res = archive.values_at(pvs=args.pvs or None, group=args.group, at=args.at)
        for s in res["samples"]:
            print("%-32s %s  %s" % (s["pv"], s["time"], json.dumps(s["value"])[:70]))
        for m in res["missing"]:
            print("%-32s *** no archived value" % m)
    elif args.cmd == "save":
        print(archive.save_snapshot(pvs=args.pvs or None, group=args.group, at=args.at, comment=args.comment))
    elif args.cmd == "show":
        print(json.dumps(archive.retrieve_snapshot(args.id), indent=1))
    elif args.cmd == "restore":
        for e in archive.restore_snapshot(args.snapshot, dry_run=args.dry_run):
            print("%-32s %-8s %s" % (e["pv"], e["outcome"], e["message"]))


if __name__ == "__main__":
    _main()
