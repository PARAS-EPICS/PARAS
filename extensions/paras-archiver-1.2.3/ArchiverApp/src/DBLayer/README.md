<p align="center"><img src="../../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# DBLayer: the database abstraction layer of the PARAS archiver

The DBLayer is to databases what OSAL is to operating systems. Everything
above it uses only `DBLayer.h`:

- the archiver's writer (`paras-archiver`),
- the retrieval CLI (`paras-archive`) and the MASAR RPC service (`paras-archive-service`),
- the Python and Qt snapshot tools (through the service: `tools/masar/`).

Each database has its own folder with one implementation of `IArchiveStore`.
Which backends are built is chosen at build time; which one is used, at run
time by `storage.type` in the archiver configuration.

```
ArchiverApp/src/DBLayer/
  DBLayer.h          public API: Sample, Snapshot, IArchiveStore, StoreConfig, createStore()
  DBSample.cpp       Sample <-> archive document (the JSON the archiver writes, spools, replays),
                     snapshots as JSON, parseTime()/formatTime()
  DBFactory.cpp      createStore(): backend by name, build-time selection
  DBJson.h           JSON text helpers for backends
  Common/            DBCrypto (MD5, SHA-256, HMAC, PBKDF2, base64: database logins),
                     DBNet (URIs, buffered TCP connection on the OSAL socket API)
  Files/             daily JSON-lines files (no database)
  PostgreSQL/        PostgreSQL 10+ (TimescaleDB optional); own protocol client, no libpq
  Redis/             Redis 5+ streams; own RESP client, no hiredis
  Mongo/             MongoDB 5+ through mongocxx
  Chunks/            binary chunk files per PV and time partition, in stages (fast disk -> SSD),
                     with a stage mover and retention: full-rate waveforms, NumPy-readable
```

The PostgreSQL and Redis clients are written on the OSAL socket API, so they
need no client library and build wherever PARAS has an OSAL. The archive
programs themselves run on Linux.

## What every backend stores

Every kind of PV the archiver reads, from CA or PVA:

| PV value | `Sample` | PostgreSQL | Redis stream entry | MongoDB / files |
|---|---|---|---|---|
| numeric scalar | `NUMBER`, 1 element | `value_num float8` | `k=num`, `v` text | `"value": 12.5` |
| waveform (numeric array) | `NUMBER`, `array`, `elementType` | `value_array float8[]` | `k=arr`, `wf` binary float64 LE | `"value": [..]` (BSON array); chunks: raw records in the IOC's type (f32, f64, i16, ...) |
| string, string array | `STRING` | `value_json jsonb` | `k=str`, `v` JSON | `"value": ".."` / `[..]` |
| enum (mbbi, bo, NTEnum) | `ENUM` index + state | `value_json jsonb` | `k=enum`, `v` JSON | `{"index":1,"choice":"On"}` |
| complete PVA structure (`store: structure`) | `structureJson` | `structure jsonb` | `st` | `"structure"` |
| alarm | severity, status, message | `severity, status, message` | `sev, stat, msg` | same names |
| EPICS time stamp (ns) | `time` | `t_ns bigint` (+ `t timestamptz`) | `t` (ns); entry ID = ms | `t` (date) + `nsec` |
| connected / disconnected | `event` | `event` | `ev` | `"event"` |

Waveforms are stored natively by each database: PostgreSQL arrays can be
sliced in SQL (`value_array[1:16]`), Redis keeps them as packed binary, so
NaN and infinities survive bit for bit (in JSON-based stores they become
`null`, read back as NaN). The HDF5 waveform file of hybrid storage
(`ArchiverApp/src/HDF5Storage.cpp`) is still supported for reading and writing; with
a database backend it is no longer needed.

## Using a backend

Archiver configuration, `storage` section:

```json
"storage": { "type": "postgresql", "uri": "postgresql://paras@archive-db:5432/paras_archive",
             "table": "samples", "timescale": false }

"storage": { "type": "redis", "uri": "redis://archive-db:6379/0", "prefix": "paras", "max_length": 0 }

"storage": { "type": "mongodb", "uri": "mongodb://archive-db:27017", "database": "paras_archive",
             "collection": "samples" }

"storage": { "type": "files", "directory": "/var/lib/paras-archiver/archive" }

"storage": { "type": "hybrid", "metadata": "postgresql", "uri": "postgresql://...",
             "waveform_file": "/var/lib/paras-archiver/waveforms.h5" }
```

| key | used by | meaning |
|---|---|---|
| `uri` | network backends | `postgresql://user[:password]@host[:port]/db`, `redis://[user[:password]@]host[:port][/db]`, `mongodb://...` |
| `password` | postgresql, redis | overrides the URI; else `PGPASSWORD` / `REDISCLI_AUTH` |
| `table` (= `collection`) | postgresql, mongodb | table / collection name (`schema.table` allowed for PostgreSQL) |
| `prefix` | redis | key prefix (default `paras`) |
| `max_length` | redis | approximate entries kept per PV stream (0: all) |
| `timescale` | postgresql | make the table a TimescaleDB hypertable when the extension is installed |
| `timeout_seconds` | postgresql, redis | connect and reply timeout (default 10) |
| `metadata` | hybrid | where everything except numeric waveforms goes |

Network stores connect on first use and reconnect after a failure: a
database that is down makes the archiver spool (and replay later, in order),
as it always did for MongoDB.

### Chunks (full-rate waveforms)

The EPICS Archiver Appliance's storage idea with PARAS's own file format:
samples go to binary files per PV and time partition in the first stage;
the archiver's stage-mover thread appends every ended partition to the next
stage (hour files into the day file, journalled against crashes) and deletes
partitions past a stage's `retention_days`.

```json
"storage": {"type": "chunks",
            "stages": [{"name": "sts", "directory": "/data/nvme/paras-sts", "partition": "hour"},
                       {"name": "mts", "directory": "/data/archive/paras-mts", "partition": "day",
                        "retention_days": 7}],
            "runs_directory": "/nas/paras/runs"}
```

```
<stage>/pv/<PV>/<part>.<etype>x<n>.dat   waveforms: N x n raw little-endian elements (f32, f64, i16, ...)
<stage>/pv/<PV>/<part>.<etype>x<n>.idx   16 bytes each: int64 t_ns, uint32 count, int8 severity, uint8 status, flags
<stage>/pv/<PV>/<part>.jsonl             scalars, strings, enums, connection events (archive documents)
```

Waveforms are kept in the element type the IOC sends (a CA `DBF_FLOAT` or
PVA `float[]` waveform takes 4 bytes per point). `numpy.memmap` reads the
files directly (`tools/masar/paras_runs.py`). Snapshots are JSON files in
`catalog` (default `<last stage>/catalog`). Selected runs
(`paras-archive run save`) are written in the same format to
`runs_directory`. Measured (`make test-archiver-load`, 2-core host): 4 waveforms x 4096 points
x 50 Hz from an IOC for 10 minutes: the archiver stored every update it
received (0 dropped, queue at most 44, writer 4.6% busy on average); 19 of
120,000 waveforms were merged in the IOC before sending, when the load
generator ran late, because a PARAS PVA monitor holds one pending update.

### PostgreSQL

Tables created on first connection (names derived from `table`):

- `<table>`: one row per event, index `(pv, t_ns)`.
- `<table>_pvs`: archived PV names with first/last time (the PV list without a scan).
- `<table>_snapshots`: MASAR snapshots (`doc jsonb` holds the whole snapshot).

Login: SCRAM-SHA-256 (the default since PostgreSQL 14), md5, password, trust.
No TLS: the server must accept non-SSL connections from the archiver host
(`pg_hba.conf` `host` line); use a trusted network or a tunnel. Example
queries:

```sql
SELECT t, value_num, severity FROM samples WHERE pv = 'LLRF:CAV1:FPWR' AND t > now() - interval '1 hour' ORDER BY t_ns;
SELECT t, value_array[1:16] FROM samples WHERE pv = 'BPM:01:WAVEFORM' ORDER BY t_ns DESC LIMIT 1;
```

### Redis

One stream per PV, `<prefix>:s:<pv>`, entry ID `<ms of the EPICS time>-<seq>`,
so time ranges are `XRANGE`/`XREVRANGE` directly:

```
redis-cli XREVRANGE paras:s:LLRF:CAV1:FPWR + - COUNT 1
redis-cli SMEMBERS paras:pvs
```

Snapshots: `<prefix>:snap:<id>` (JSON), `<prefix>:snapinfo:<id>` (hash),
`<prefix>:snaps` (sorted set by time). A time stamp that goes backwards is
stored under the last entry's millisecond (stream IDs must grow); its true
time stays in the `t` field. RESP2, no TLS, no Cluster.

### MongoDB

Unchanged from earlier PARAS versions: time-series collection (`t`, `meta`),
documents exactly as the archiver writes them; snapshots in
`<collection>_snapshots`. Needs the C++ driver at build time.

## Build-time selection

```
make      # paras-archiver, paras-archive, paras-archive-service
make archiver-info                                                 # what is built in
ARCHIVER_DB_POSTGRES=n   ARCHIVER_DB_REDIS=n                       # leave a backend out (default y)
ARCHIVER_MONGO=y|n       ARCHIVER_HDF5=y|n                         # found automatically
```

`paras-archiver --help` lists the storage types of the binary. A
configuration naming a type that is not built in is refused with the
switch that would add it.

## Snapshots (MASAR)

A snapshot is the last archived value of each PV of a group at a time
(`valuesAt`), stored with a name, comment and author. Snapshots are records:
saving an id that exists is refused. The retrieval API on top
(`ArchiverApp/src/Retrieval`) is the same for the CLI and the RPC service; see
`tools/masar/README.md` for the Python and Qt tools.

## Adding a backend

1. Create `DBLayer/<Name>/DB<Name>.cpp` implementing `IArchiveStore`
   (write, listPVs, history, latest, saveSnapshot, listSnapshots,
   loadSnapshot; `valuesAt` and `writeDocuments` have defaults).
2. Add `createXxxStore()` to `DBLayer.h` and an entry in `DBFactory.cpp`.
3. Add the sources to `DBLAYER_CPP_SOURCES` with an `ARCHIVER_DB_<NAME>` switch.
4. Run it through the conformance suite: add a block to `main()` in
   `tests/DBLayerTest.cpp` (and a server start to `tests/dblayer_test.py`).

## Tests

| target | what |
|---|---|
| `make test-archiver-load` | 4 x 4096-point waveforms at 50 Hz from an IOC into the chunk store, every waveform checked (`PARAS_LOAD_SECONDS=600` for 10 minutes) |
| `make test-dblayer` | codec, crypto vectors, URIs, time parsing; the conformance suite on files, chunks (plus stage moves, retention, crash and journal recovery, element types), PostgreSQL (SCRAM and md5 users, `schema.table`) and Redis (password, db select), each server started privately by `tests/dblayer_test.py` |
| `make test-archive-retrieval` | IOC → archiver → files / PostgreSQL / Redis → CLI, RPC service, Python helper → restore into the IOC; migrate files → each database |
| `make check-archiver-mongo` | MongoDB backend compile check against `tests/mongostub` (a real MongoDB: `make test-archiver-mongo`) |
| `make check-archiver-hdf5` | hybrid storage and its HDF5 reader compile check against `tests/hdf5stub` |
