<p align="center"><img src="../../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS archive for MASAR snapshot tools (Python and Qt)

The Python and Qt MASAR machine-retrieval and snapshot tools pull archived
data from the PARAS archive and apply it to PVs, whatever database the
archive uses (PostgreSQL, Redis, MongoDB, files, hybrid HDF5; see
`ArchiverApp/src/DBLayer/README.md`). The GUIs never open the database: they call
the archive service.

```
  Python tool ─┐                                   ┌─ PostgreSQL
  Qt tool ─────┼─ pvAccess RPC ─ paras-archive-service ─ DBLayer ─┼─ Redis
  paras-archive --service ┘    (PARAS:ARCHIVE)                    ├─ MongoDB
                                                                  └─ files / HDF5
  restore: the tool writes the values with its own client (p4p, PARAS client, pvput/caput)
```

## 1. Run the service

It reads the archiver's own configuration (storage section) and its
optional `masar` section:

```json
"masar": {
  "service": "PARAS:ARCHIVE",
  "groups": {
    "RFQ":  ["RFQ:LLRF:AMP", "RFQ:LLRF:PHASE", "RFQ:LLRF:PICKUP_WF"],
    "LEBT": ["LEBT:SOL1:I", "LEBT:SOL2:I", "LEBT:STR1:X", "LEBT:STR1:Y"]
  }
}
```

Groups are MASAR configurations; without them the archived PVs form the
group `all`.

```
make
./bin/LINUX/paras-archive-service --config archiver.json      # --shell for the IOC shell
```

Functions (argument `function`; MASAR names `retrieveServiceConfigs` and
`retrieveServiceEvents` are accepted too):

| function | arguments | result |
|---|---|---|
| `listGroups` | | groups and their PVs |
| `listPVs` | `pattern` (glob) | archived PV names |
| `valuesAt` | `group` or `pvs`, `at` | last archived value of each PV at `at` (default now) |
| `saveSnapshot` | `group` or `pvs`, `at`, `name`, `comment`, `author` | snapshot id |
| `listSnapshots` | `name` | snapshots, newest first |
| `retrieveSnapshot` | `id` | the snapshot's values |
| `history` | `pv`, `start`, `end`, `limit`, `values` | events, oldest first |
| `info` | | archive description |

Times: `2026-12-06T08:15:30Z`, `2026-12-06 13:45:30+05:30`, `1765000000.5`,
`now`, `now-10m`, `-3600`. Results are NTTables (`pvcall` shows them; a PV
without archived value is a row with event `missing`); with `format=json`
an NTScalar string holding the JSON result, which the Python and Qt helpers use.

```
paras-pvcall PARAS:ARCHIVE function=listGroups
paras-pvcall PARAS:ARCHIVE function=saveSnapshot group=RFQ comment="before conditioning"
paras-pvcall PARAS:ARCHIVE function=valuesAt group=RFQ at=now-2h
```

The same from the command line, with the database directly or through the service:

```
paras-archive --config archiver.json snapshot list
paras-archive --service PARAS:ARCHIVE at --group RFQ --at "2026-12-06 09:00:00+05:30"
paras-archive --service PARAS:ARCHIVE restore --snapshot 20261206T033000Z-3fa9c2 --dry-run
paras-archive --service PARAS:ARCHIVE restore --snapshot 20261206T033000Z-3fa9c2 --yes
```

`restore` writes only with `--yes` (or checks with `--dry-run`), waits for each
put to complete, and reports per PV: written, checked, skipped (connection
events, structure-only values: restore the member PVs of a group PV) or
failed (not connected, read-only, put error).

## 2. Python: `paras_masar.py`

Standard library only. Transport: p4p when installed, else the PARAS tool
`paras-pvcall` (set `PARAS_BIN` to the PARAS core's `bin/LINUX` directory or put
the tools on `PATH`); or, without a service, the `paras-archive` CLI with the
archiver configuration.

```python
import sys; sys.path.insert(0, "<PARAS>/tools/masar")
from paras_masar import ArchiveClient, sample_value

archive = ArchiveClient(service="PARAS:ARCHIVE")           # or ArchiveClient(config="archiver.json")
groups = archive.list_groups()
snap_id = archive.save_snapshot(group="RFQ", comment="before conditioning")
for s in archive.list_snapshots(name="RFQ"):
    print(s["id"], s["at"], s["comment"])

snap = archive.retrieve_snapshot(snap_id)
for row in snap["samples"]:
    print(row["pv"], row["time"], sample_value(row))     # waveforms come as lists of floats

report = archive.restore(snap["samples"], dry_run=True)   # check: connected, value present
report = archive.restore(snap["samples"])                 # write
```

`values_at(group=..., at=...)` gives the machine state at any archived time
without saving a snapshot first. Command line: `python3 paras_masar.py --service PARAS:ARCHIVE snapshots`.

## 3. Qt: the MasarViewer and `qt/ParasArchiveClient`

**MasarViewer** (paras-apps `Apps/MasarViewer`, C++, Qt 5.15/6) is the
MASAR Viewer on this service: systems and configs, snapshot search by
description, author and time, display, restore with *Not Restore* and PV
search, compare with the live machine and between snapshots, export, ramping.
See its README.

The class it uses:

A QObject over the C++ service client (`ArchiverApp/src/Retrieval/ArchiveRpcClient.h`)
and restore (`ArchiverApp/src/Retrieval/Restore.h`), QtCore only (Qt 5.15, Qt 6).

```
make
```

In the GUI's `.pro` (a paras-apps application, after `include(../../configure/APP.pri)`,
which links the PARAS client):

```
PARAS_ROOT = $$PARAS
include($$PARAS_ARCHIVER/tools/masar/qt/paras_archive_client.pri)
```

```cpp
ParasArchiveClient archive("PARAS:ARCHIVE");
connect(&archive, &ParasArchiveClient::error, this, &MainWindow::showError);
const QVariantList snapshots = archive.listSnapshots("RFQ");
const QVariantList rows = archive.retrieveSnapshot(snapshots.first().toMap()["id"].toString());
const QVariantList check = archive.restore(rows, /*dryRun=*/true);
```

`listConfigs(system, pattern)` gives configs with system and description;
`listSnapshots(name, comment, author, start, end)` filters; `liveValues(pvs)`
reads the machine now. Calls block up to the timeout; run them off the GUI thread
(`QtConcurrent::run`, `QThread::create`) for large snapshots. An existing
QEFramework masarClient can keep its widgets and replace its MASAR service
calls by these methods.

## 4. Selected runs for ML: `paras_runs.py`

A run is a time window of a group of PVs copied out of the archive at full
rate into a location of its own, kept after the archive's retention:

```
paras-archive --config archiver.json run save rfq-scan-17 --start "2026-12-06 14:00:00+05:30" \
    --end "2026-12-06 14:20:00+05:30" --group RFQ-LLRF --comment "RFQ power scan" [--to /nas/runs/rfq-scan-17]
paras-archive --config archiver.json run list
```

```python
from paras_runs import Run, read_waveforms
run = Run("/nas/paras/runs/rfq-scan-17")
t, wf = run.waveforms("RFQ:LLRF:PICKUP_WF")      # t: int64 ns; wf: (N, 4096) memmap in the IOC's dtype
sp = run.events("RFQ:LLRF:AMP_SP")               # scalars: archive documents with t_ns
# or straight from the archive's stages, any window within the last 7 days:
t, wf = read_waveforms(["/data/nvme/paras-sts", "/data/archive/paras-mts"], "RFQ:LLRF:PICKUP_WF",
                       start="2026-12-06T08:00:00Z", end="2026-12-06T08:05:00Z")
```
