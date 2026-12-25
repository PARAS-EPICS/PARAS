<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS data archiver

`paras-archiver` logs PVs over Channel Access or pvAccess chosen per PV, using
the PARAS client core. It writes through the **DBLayer**
(`ArchiverApp/src/DBLayer/README.md`), the archiver's database abstraction layer
(as OSAL is for operating systems): PostgreSQL, Redis, MongoDB, JSON-lines
files, and hybrid waveform storage (HDF5 numeric sample arrays plus any of
those for the rest). Every backend stores waveforms as well as scalars,
strings, enums and structures.

Since 4.13 the archive can be read back and applied to PVs:

- `paras-archive`: history, values at a time, MASAR snapshots, restore to
  PVs, migrate between storages (e.g. hybrid HDF5 + MongoDB to PostgreSQL);
- `paras-archive-service`: the same as a pvAccess RPC service for the
  Python and Qt MASAR snapshot tools (`tools/masar/README.md`).

| storage.type | needs | waveforms |
|---|---|---|
| `postgresql` | a PostgreSQL 10+ server (no client library) | `float8[]` column |
| `redis` | a Redis 5+ server (no client library) | binary float64 in the stream entry |
| `mongodb` | MongoDB 5+ and the mongocxx driver at build time | BSON array |
| `files` | nothing | JSON array |
| `chunks` | nothing (local or network file system) | raw binary in the IOC's element type, stages + retention |
| `hybrid` | HDF5 at build time, plus `metadata` (any of the above) | HDF5 appendable-v3 |

```
paras-archiver --config archiver.json [--status-seconds 10]
```

The IOCs are found with the usual `EPICS_CA_*` and `EPICS_PVA_*`
environment. Every `--status-seconds` it prints a status line (channels
connected, readings received, stored, filtered by deadbands, spooled,
replayed, dropped, queued, spool files, last error). Ctrl-C or SIGTERM stops
it after storing, or spooling, everything received.

## Step by step

### 1. MongoDB server

Install MongoDB 5.0 or newer (time-series collections) from mongodb.com: packages exist for RHEL/CentOS,
Ubuntu and Debian. Then:

```sh
sudo systemctl enable --now mongod
mongosh --quiet --eval 'db.runCommand({ping: 1})'           # { ok: 1 }
df -h /var/lib/mongo                                          # MongoDB stops when this disk is full
```

Put MongoDB's data on a disk with room to grow, not on a small system disk shared with logs: set
`storage.dbPath` in `/etc/mongod.conf` (on SELinux systems also label the directory:
`semanage fcontext -a -t mongod_var_lib_t '/home/mongodb(/.*)?'` and `restorecon -R /home/mongodb`).
For a machine others can reach, enable access control and put the user in the archiver's URI
(`mongodb://user:password@host:27017`).

### 2. MongoDB C++ driver

The archiver needs mongocxx and bsoncxx (3.x or newer):

* Ubuntu/Debian: `sudo apt install libmongocxx-dev libbsoncxx-dev`
* otherwise build the C driver and then the C++ driver from source (cmake, `make install`), into
  `/usr/local` or a prefix of your own.

Hybrid waveform mode also needs the HDF5 development library:

```sh
sudo apt install libhdf5-dev          # Ubuntu/Debian/Linux Mint (pkg-config name hdf5-serial)
sudo dnf install hdf5-devel           # RHEL/Rocky/Fedora (no pkg-config file; found by its header)
```

The build finds HDF5 by pkg-config (`hdf5` or `hdf5-serial`), else by `hdf5.h`
in `/usr/include`, `/usr/include/hdf5/serial` or `/usr/local/include`. For an
installation elsewhere (a conda environment, a build from source) give its
prefix: `make ARCHIVER_HDF5_PREFIX=$CONDA_PREFIX`. `make -C ArchiverApp archiver-info` shows
what was found; `ARCHIVER_HDF5=n` builds without it (hybrid storage then
refuses to start with a clear message).

### 3. Build and check

```sh
make -C ArchiverApp archiver-info        # ARCHIVER_MONGO and ARCHIVER_HDF5
make       # bin/LINUX/paras-archiver
make -C ArchiverApp test-archiver-mongo  # ArchiverMongoTest: PASS
```

`archiver-info` shows where the driver was found (prefix, pkg-config) and its version; for a driver in
an unusual place give `ARCHIVER_MONGO_PREFIX=<dir>`. `test-archiver-mongo` checks the driver against your
running MongoDB with a PARAS IOC it starts itself; its last check deliberately connects to a port with
no MongoDB, so a `connection refused` line there is expected.

### 4. Configure

List the PVs, the protocol of each, and the storage (keys: [Configuration](#configuration)):

```json
{
  "name": "linac",
  "default_protocol": "pva",
  "storage": {"type": "hybrid", "uri": "mongodb://localhost:27017",
              "database": "paras_archive", "collection": "samples",
              "waveform_file": "/var/lib/paras-archiver/waveforms.h5",
              "spool_directory": "/home/archiver/spool"},
  "pvs": ["PARAS:SIM:STATUS:STATE",
          {"name": "PARAS:SIM:STATUS:S_POS", "deadband": 0.05},
          {"name": "RFQ:LLRF:AMP_RB", "protocol": "ca", "deadband": 0.1},
          {"name": "PARAS:SIM:STATUS:HEARTBEAT", "mode": "scan", "period": 10},
          {"name": "BPM:01:WAVEFORM", "mode": "both", "period": 0.1}]
}
```

Keep the spool directory on a disk with room: it holds what could not be stored while MongoDB is
unavailable (up to `max_spool_mb`).

### 5. Run

The IOCs are found as by any EPICS client. For IOCs on other machines:

```sh
export EPICS_CA_ADDR_LIST="10.0.0.12 10.0.0.13"   EPICS_CA_AUTO_ADDR_LIST=NO
export EPICS_PVA_ADDR_LIST="10.0.0.12 10.0.0.13"  EPICS_PVA_AUTO_ADDR_LIST=NO
./bin/LINUX/paras-archiver --config linac.json --status-seconds 60
```

A quick test against the demo IOC: start `$PARAS/bin/LINUX/CAPVAServerDemo tests/db/ca_e2e.db
$PARAS/dbd/parasSupport.dbd` (the core's), archive `XP:AO` (PVA and CA) and `MBB:MBBO`, and `caput XP:AO 12.5`.

### 6. Read the status line

```
connected 4/4  received 8  stored 12  filtered 0  spooled 0  replayed 0  dropped 0  queued 0  spool files 0
```

| Field | Meaning |
| --- | --- |
| `connected` | subscriptions connected / configured |
| `received` | readings from the IOCs; every monitor starts with the current value, so this equals the number of subscriptions right after start |
| `stored` | documents written: readings and connection events (one `connected` per subscription at start) |
| `filtered` | readings inside their deadband, not stored |
| `spooled`, `replayed`, `spool files` | batches that could not be stored, written to the spool, and replayed later |
| `dropped` | lost: the queue (`max_queue`) or the spool (`max_spool_mb`) was full |
| `queued` | readings waiting for the writer |

With nothing changing in the IOCs, all counters stay constant. Growth of `stored` without changes, or
`connected` dropping, points to connection problems (below).

### 7. Look at the data

```js
// mongosh
use paras_archive
db.samples.distinct("meta.pv")
db.samples.aggregate([{$group: {_id: {pv: "$meta.pv", protocol: "$meta.protocol"}, n: {$sum: 1}, newest: {$max: "$t"}}}])
db.samples.find({event: "value"}, {_id: 0, t: 1, "meta.pv": 1, value: 1, severity: 1}).sort({t: -1}).limit(10)
db.samples.find({event: {$ne: "value"}}).sort({t: -1})            // connection history
```

Hybrid storage keeps waveform samples in HDF5 (see *Waveform snapshots and
hybrid storage*); inspect them with `tools/paras_waveform_inspect.py`. With
`waveform_references: true`, each waveform also has a reference document:

```python
import h5py

# `waveform` is the embedded field of one reference document in MongoDB.
with h5py.File(waveform["file"], "r") as archive:
    samples = archive[waveform["dataset"]][waveform["row"], :]
```

Times are UTC. A PV archived over both protocols has the same `t` in both documents: the IOC's time
stamp. Export: `mongoexport --db paras_archive --collection samples --query '{"meta.pv": "XP:AO"}' --type csv --fields t,value --out xp_ao.csv`.

### 8. Run it as a service

```ini
# /etc/systemd/system/paras-archiver.service
[Unit]
Description=PARAS archiver
After=network-online.target mongod.service

[Service]
User=archiver
WorkingDirectory=/home/archiver
Environment=EPICS_CA_ADDR_LIST=10.0.0.12 EPICS_CA_AUTO_ADDR_LIST=NO
Environment=EPICS_PVA_ADDR_LIST=10.0.0.12 EPICS_PVA_AUTO_ADDR_LIST=NO
ExecStart=/opt/paras/bin/paras-archiver --config /home/archiver/linac.json --status-seconds 300
Restart=on-failure

[Install]
WantedBy=multi-user.target
```

`sudo systemctl enable --now paras-archiver`; the status lines go to `journalctl -u paras-archiver`.
SIGTERM (systemctl stop) stores or spools everything received before the archiver exits.

### Troubleshooting

| Symptom | Cause and fix |
| --- | --- |
| `connected 0/N` | IOCs not found: `EPICS_CA_ADDR_LIST` / `EPICS_PVA_ADDR_LIST`, firewall (CA 5064-5065, PVA 5075-5076), VirtualBox NAT (use bridged or host-only networking) |
| `"type": "mongodb"` stops at start: built without the driver | step 3: `archiver-info`, then rebuild `paras-archiver` |
| `spooled` grows, last error `connection refused` | MongoDB not running: `systemctl status mongod`; the spool is replayed when it is back |
| MongoDB stopped with `No space left on device` in `/var/log/mongodb/mongod.log` | the disk under `dbPath` is full: free space, move `dbPath` (step 1); start mongod, which recovers from its journal |
| PVA channels reconnect regularly, `stored` grows without changes | PARAS before 2.16.3. Run with `PARAS_CLIENT_DEBUG=1`: the client reports every lost connection with its reason and the liveness probes |
| `dropped` above 0 | the input rate exceeds MongoDB's: deadbands, scan mode, a larger `batch_size`, or a faster disk for MongoDB (see [Throughput](#throughput)) |

## Configuration

```json
{
  "name": "awa-gun",
  "default_protocol": "pva",
  "storage": {
    "type": "mongodb",
    "uri": "mongodb://localhost:27017",
    "database": "paras_archive",
    "collection": "samples",
    "spool_directory": "/var/lib/paras-archiver/spool",
    "max_spool_mb": 1024,
    "batch_size": 500,
    "flush_seconds": 1.0
  },
  "pvs": [
    "PARAS:SIM:STATUS:STATE",
    {"name": "PARAS:SIM:STATUS:S_POS", "deadband": 0.01},
    {"name": "LLRF:CAV1:FPWR", "protocol": "ca", "deadband": 0.1},
    {"name": "LLRF:CAV1", "store": "structure"},
    {"name": "PARAS:SIM:STATUS:HEARTBEAT", "mode": "scan", "period": 10}
  ]
}
```

| Key | Meaning | Default |
| --- | --- | --- |
| `name` | this archiver, stored in every document | `paras-archiver` |
| `default_protocol` | `ca` or `pva`, for PVs that do not name one | `pva` |
| `default_queue_size` | pvAccess monitor queue asked of the IOC (pvRequest `record[queueSize=N]`), 0..1000; 0 leaves the server's default. A PARAS IOC caps it at `PARAS_PVA_MONITOR_QUEUE_MAX` (32); CA ignores it | 8 |
| `storage.type` | `mongodb`, `files` or `hybrid` | `files` |
| `storage.waveform_file` | HDF5 file for numeric waveform snapshots in hybrid mode | `waveforms.h5` |
| `storage.waveform_references` | hybrid: also store a small reference document per waveform in MongoDB (no samples) | `false` |
| `storage.uri`, `database`, `collection` | MongoDB target | `mongodb://localhost:27017`, `paras_archive`, `samples` |
| `storage.directory` | files: daily `YYYY-MM-DD.jsonl` (UTC) | `archive` |
| `storage.spool_directory`, `max_spool_mb` | where batches wait while the storage is unavailable, and how much may wait | `spool`, 1024 |
| `storage.batch_size`, `flush_seconds` | a batch is written when it is full or this old | 500, 1.0 |
| `storage.max_queue` | readings waiting for the writer; beyond it the oldest are dropped | 200000 |
| `pvs[]` | a name, or an object: | |
| `name` | the PV | |
| `protocol` | `ca` or `pva` (the same name may be listed once per protocol) | `default_protocol` |
| `mode` | `monitor`: every update; `scan`: every `period` seconds; `both`: monitor plus periodic scan | `monitor` |
| `deadband` | numeric scalars: a reading is stored when it differs from the last stored by at least this much, or when the alarm severity changes. In mode `both` it filters the monitor updates only; the scan baseline is always stored | 0 (every update) |
| `store` | `value`; `structure` (value and the complete pvAccess value); `auto`: the value, or the complete structure when there is no `value` field (group PVs) | `auto` |
| `queue_size` | this PV's monitor queue, as `default_queue_size` | `default_queue_size` |

The configuration is checked completely at start; an error names the entry
and the problem (`pvs[3] (LLRF:CAV1:FPWR): protocol must be "ca" or "pva"`).

## Full-rate waveforms (chunks)

For waveforms at high rate, for example 4 x 4096 points at 50 Hz kept for
ML, use `"type": "chunks"` (`config/archiver-waveforms-ml.example.json`):
stages as in the EPICS Archiver Appliance (a fast first stage, then a larger
one with `retention_days`), a stage-mover thread in the archiver, waveforms
as raw arrays NumPy reads directly, and selected runs copied out at full
rate before the retention removes them:

```
paras-archive --config archiver.json run save rfq-scan-17 --start ... --end ... --group RFQ-LLRF
python3 -c "from paras_runs import Run; t, wf = Run('/nas/paras/runs/rfq-scan-17').waveforms('RFQ:LLRF:PICKUP_WF')"
```

Sizing: data rate = PVs x points x rate x element size. 4 x 4096 x 50 Hz is
3.3 MB/s for float (283 GB/day) and 6.6 MB/s for double (566 GB/day), so 7
days take 2 to 4 TB; size the first stage for one partition plus the move
grace. Readings pass through the archiver in binary form (JSON only for the
spool), the writer appends files, and `--status-file status.json` reports
the stored rate, writer load and stage moves every status period.

## PostgreSQL and Redis

```json
"storage": {"type": "postgresql", "uri": "postgresql://paras@archive-db:5432/paras_archive", "table": "samples"}
"storage": {"type": "redis", "uri": "redis://archive-db:6379/0", "prefix": "paras"}
```

Passwords: in the URI, `storage.password`, or `PGPASSWORD` / `REDISCLI_AUTH`.
Tables and keys, example SQL and redis-cli queries: `ArchiverApp/src/DBLayer/README.md`.
Both are built by default (`ARCHIVER_DB_POSTGRES`, `ARCHIVER_DB_REDIS`);
`make -C ArchiverApp archiver-info` shows what a build has. Outages spool and replay as for
MongoDB (see Storage outages).

## Retrieval, snapshots and restore (MASAR)

```
paras-archive --config archiver.json at --group RFQ --at now-1h
paras-archive --config archiver.json snapshot save --group RFQ --comment "before conditioning"
paras-archive --config archiver.json restore --snapshot ID --dry-run      # then --yes
paras-archive --config hybrid.json migrate --to postgresql.json          # HDF5 waveforms into PostgreSQL
paras-archive-service --config archiver.json                             # PARAS:ARCHIVE for the GUIs
```

PV groups (MASAR configurations) and the service name are the configuration's
`masar` section; see `tools/masar/README.md`.

## Waveform snapshots and hybrid storage

Set `storage.type` to `hybrid` to store numeric array waveforms in HDF5 while
everything else goes to MongoDB (`config/archiver-hybrid.example.json`). The
layout, *appendable-v3*, keeps one extendible, chunked stream per PV and
waveform length:

```text
/waveforms/BPM%3A01%3AWAVEFORM/length_2048/
    samples         [records, 2048]  float64
    timestamp_ns    [records]        int64   IOC time stamp
    sample_count    [records]        uint32
    sequence        [records]        uint64  continuous per stream
    acquisition     [records]        uint8   0 = monitor, 1 = scan
    alarm_severity  [records]        int16   0..3; -1 = not recorded
    alarm_status    [records]        int16   EPICS alarm condition; -1 = not recorded
    event_id        [records]        16-character id of the archived reading
    commit          [records]        uint8   1 = row complete
```

PV names are percent-encoded as path components (everything except letters,
digits, `_` and `-`). A PV that changes its number of samples gets a new
`length_N` stream. `samples` uses 16-row chunks with shuffle and deflate;
the other datasets 256-row chunks.

**What goes where.** By default (split storage) a numeric waveform is stored
only in HDF5, alarm included; MongoDB receives scalars, strings, enumerations,
structures and connection events, and never a waveform document. Set
`storage.waveform_references: true` to also store, per waveform, the reading's
document without `value` and `structure` but with a `waveform` field
(`file`, `group`, `dataset`, `row`, `points`, `element_type`, `layout`,
`event_id`): the waveforms can then be found by time and alarm in MongoDB.
String arrays, one-element arrays and structures stay in MongoDB as JSON.

**Writing and recovery.** Each row is written with `commit` = 0, flushed, then
marked 1 and flushed again; on open, rows after the last complete one are
dropped. Rows are written before their batch reaches MongoDB, and the event id
of every recent row (the last 8192 of each stream) is kept, so a batch replayed
from the spool after a MongoDB outage does not append a waveform twice. The
commit marker protects against a half-written row, not against a damaged HDF5
file if the process dies in the middle of an HDF5 write; keep backups, and
start a new `waveform_file` periodically (daily, weekly) for long campaigns.

Files written by 2.17.2 before the alarm columns existed get them on open,
the older rows marked -1. Files of the earlier snapshot layout (v1/v2) are not
migrated: give the archiver a new `waveform_file`.

One archiver process per HDF5 file: the writer keeps it open. Reading while
it runs (`h5py`, `h5ls`, the tools below) may be refused by HDF5's file
locking; `HDF5_USE_FILE_LOCKING=FALSE` lets the reader in, and the rows with
`commit` = 1 are the complete ones. For a guaranteed consistent view read a
copy, or stop the archiver.

**Mode `both`** reads by monitor and by a periodic scan; each row and document
carries its acquisition. A scan of an unchanged PV carries the same IOC time
stamp as the monitor update before it, so equal neighbouring time stamps are
expected. A `deadband` filters only the monitor updates.

**Rate.** Every waveform costs two file flushes. That suits waveforms at up to
some tens of Hz in total; for higher rates benchmark on the target disk first.

**Tools.**

```sh
tools/paras_waveform_inspect.py /var/lib/paras-archiver/waveforms.h5                  # streams
tools/paras_waveform_inspect.py /var/lib/paras-archiver/waveforms.h5 BPM:01:WAVEFORM  # one PV
tools/paras_archiver_healthcheck.py --hdf5 /var/lib/paras-archiver/waveforms.h5        # MongoDB, HDF5, spool, disk
```

`make -C ArchiverApp test-archiver` includes `ArchiverHDF5Test` when HDF5 is found (both
storage policies, replay, recovery), and otherwise compiles the hybrid code
against a stand-in header.

## Documents

One document per reading, and one per connection change:

```json
{"t": {"$date": {"$numberLong": "1794251234123"}}, "nsec": 123456789,
 "meta": {"pv": "LLRF:CAV1:FPWR", "protocol": "pva", "archiver": "awa-gun"},
 "event": "value", "value": 12.4, "type": "epics:nt/NTScalar:1.0",
 "severity": 0, "status": 0, "message": "NO_ALARM",
 "received": {"$date": {"$numberLong": "1794251234131"}}, "time_source": "ioc"}
```

| Field | Content |
| --- | --- |
| `t` | the IOC's time stamp (milliseconds; `nsec` keeps the nanoseconds). A reading without an IOC time (a record never processed) and connection events use the archiver's clock, marked `"time_source": "received"` |
| `meta` | PV, protocol and archiver: the time-series metadata |
| `event` | `value`, `connected` or `disconnected` |
| `value` | number, text, array, or for enumerations `{"index": 2, "choice": "High"}` |
| `structure` | the complete pvAccess value as JSON (group PVs, NTTable, ...) |
| `type` | the pvAccess type ID (pvAccess only) |
| `severity`, `status`, `message` | the alarm |
| `received` | when the archiver received it |

The documents are MongoDB extended JSON. The file storage and the spool hold
exactly the text MongoDB receives, so a file archive can be loaded later with
`mongoimport --db paras_archive --collection samples --file 2026-11-11.jsonl`.

## Storage outages

Batches that cannot be stored (MongoDB down, network, timeouts) are written
to the spool directory. While anything is spooled, new batches are spooled
behind it; the spool is replayed oldest first, retried every second, so
documents reach MongoDB in the order they were received. A spool left by an
earlier run is replayed at start. When the spool would exceed `max_spool_mb`,
its oldest files are dropped and counted as `dropped`.

A batch that MongoDB stored only in part is spooled whole, so a few
documents may be stored twice in that case.

## MongoDB

The collection is created on the first write as a **time-series collection**
(MongoDB 5.0 or newer): `timeField: "t"`, `metaField: "meta"`,
`granularity: "seconds"`. An existing collection is used as it is.

### Building with the driver

The archiver is built in CA configurations on Linux
(`make`). The
MongoDB storage is built in when the MongoDB C++ driver (mongocxx and
bsoncxx, 3.x or newer) is found, in this order:

1. `ARCHIVER_MONGO_PREFIX=<dir>`: headers in `<dir>/include/mongocxx/v_noabi`
   and `<dir>/include/bsoncxx/v_noabi`, libraries in `<dir>/lib64` or
   `<dir>/lib`;
2. `pkg-config libmongocxx`;
3. a well-known prefix: `/usr/local/share/mongo-c-driver`, `/usr/local`,
   `/opt/mongo-cxx-driver`.

The library directory is recorded in the program (rpath), so it runs without
`LD_LIBRARY_PATH`. The archiver's sources are compiled as C++17 (newer
drivers need it, older 3.x drivers accept it; `ARCHIVER_MONGO_STD` overrides).
`ARCHIVER_MONGO=n` leaves the driver out; without it, `"type": "mongodb"`
stops at start with a message saying so.

`make -C ArchiverApp archiver-info` shows what was found:

```
ARCHIVER_MONGO        = y (found by prefix)
ARCHIVER_MONGO_PREFIX = /usr/local/share/mongo-c-driver
compile flags         = -std=c++17 -DPARAS_WITH_MONGO -I/usr/local/share/mongo-c-driver/include/mongocxx/v_noabi -I/usr/local/share/mongo-c-driver/include/bsoncxx/v_noabi
link flags            = -L/usr/local/share/mongo-c-driver/lib64 -Wl,-rpath,/usr/local/share/mongo-c-driver/lib64 -lmongocxx -lbsoncxx
mongocxx version      = 3.6.7
```

The collection is created with the generic `create` command, so any 3.x
driver works; a server older than MongoDB 5.0 refuses the time-series
options and the first insert creates an ordinary collection instead.

### Checking the driver and MongoDB

`make -C ArchiverApp test-archiver-mongo` runs
the archiver against your MongoDB (`PARAS_TEST_MONGO_URI`, default
`mongodb://localhost:27017`) and a PARAS CA+PVA server it starts itself. It
prints the driver version and the collection type, and checks that the
storage writes and the documents come back with real BSON dates, a live
archive over CA and PVA (a number, an enumeration, a group PV), and that an
unreachable server is refused within seconds. It uses the database
`paras_archiver_test` and drops its collection at the end.

Queries (mongosh):

```js
use paras_archive
db.samples.find({"meta.pv": "LLRF:CAV1:FPWR",
                 t: {$gte: ISODate("2026-11-11T08:00:00Z"), $lt: ISODate("2026-11-11T09:00:00Z")}})
          .sort({t: 1})
db.samples.find({"meta.pv": "PARAS:SIM:STATUS:STATE", event: {$ne: "value"}})   // connection history
db.samples.aggregate([{$match: {"meta.pv": "LLRF:CAV1:FPWR"}},
                      {$group: {_id: {$dateTrunc: {date: "$t", unit: "minute"}}, mean: {$avg: "$value"}}},
                      {$sort: {_id: 1}}])
```

## Throughput

The archiver monitors (one subscription per PV; `get` only for `"mode": "scan"`), builds one document
per update and stores them in batches. `make -C ArchiverApp archiver-bench BENCH_ARGS="--records N --protocol pva
--storage memory|files|mongodb"` measures it: N calc records counting up every 10 ms on a PARAS IOC
it starts itself (`--uri` for another MongoDB; it writes to the database `paras_archiver_bench`).

| Measurement | Result |
| --- | --- |
| archiver alone (one core shared with the IOC) | every update received: up to 36 000 PVA updates/s at 50 % of a core; the IOC was the limit |
| file storage | 28 000 documents/s (fsync per batch) |
| MongoDB 8.0, mongocxx 3.7.1, a shared system disk | **11 000-12 000 documents/s sustained**; above that the queue absorbs bursts (200 000 documents by default) |

### Updates merged in the IOC

A pvAccess server holds a few updates per monitor while its sender waits for
the network or the client. PARAS (4.14 and earlier) and many servers hold one:
a second update arriving first replaces it, and the archiver never sees the
first. At 4 waveforms x 4096 points x 50 Hz about 1 % of waveforms were lost
that way on a busy VM. Since 4.15 the archiver asks each IOC for a queue of
`default_queue_size` (8) updates per monitor, and a PARAS IOC keeps up to 32.
When the queue is full anyway, the IOC merges into the newest pending update
and sets its overrun bits; the archiver counts these as `IOC overruns` in the
status line (`ioc_overruns` in `--status-file`). Anything above 0 means updates
were lost before reaching the archiver: raise `queue_size` for that PV, or look
at the network and the IOC's CPU.

`make -C ArchiverApp test-archiver-load` runs 4 x 4096 x 50 Hz against a PARAS IOC and fails
if any waveform is missing (`PARAS_LOAD_STRICT=0` to only report IOC merging,
`PARAS_LOAD_QUEUE=N` to try another queue, `PARAS_LOAD_SECONDS=600` for ten
minutes).

Find your own limit by stepping the load: the highest `--records` that ends with `dropped 0, spooled 0`
and a small queue. Remove the benchmark data afterwards
(`mongosh --eval 'db.getSiblingDB("paras_archiver_bench").dropDatabase()'`); the benchmark fills the disk
like any archive.

## Tests

DBLayer and retrieval: `make -C ArchiverApp test-dblayer` (every backend against private
PostgreSQL and Redis servers) and `make -C ArchiverApp test-archive-retrieval` (IOC to
database to CLI, service, Python helper, and restore back into the IOC).


`make -C ArchiverApp test-archiver`: against a
PARAS CA+PVA server, CA and PVA channels, deadbands, an enumeration, a group
PV, scan mode, the storage going offline (spool, in-order replay, nothing
lost or stored twice), connection events across a server restart, stop
storing what is queued, the spool limit, the file storage, and a smoke test
of the program. `check-archiver-mongo` compiles the MongoDB storage against
stand-in headers (`tests/mongostub`); `test-archiver-mongo` tests it against a
real MongoDB (passed with mongocxx 3.7.1 and 3.11.1, MongoDB 8.0).
