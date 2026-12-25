<p align="center"><img src="../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS Archiver
## Architecture, Storage Rules, Acquisition Modes and Getting Started

**Technical User and Developer Guide**

**Project:** PARAS Accelerator Control and Data Acquisition Framework  
**Component:** PARAS Archiver  
**Storage architecture:** DBLayer (PostgreSQL, Redis, MongoDB, files) or hybrid HDF5 + DBLayer metadata  
**HDF5 layout:** Appendable-v3 with commit markers  
**MongoDB driver:** mongocxx 3.11.1  
**Interface:** EPICS PVAccess (PVA), with Channel Access (CA) support where configured

---

> **PARAS 4.13:** storage goes through the DBLayer (`DBLayer/README.md`):
> `storage.type` can be `postgresql`, `redis`, `mongodb`, `files` or `hybrid`
> (whose `metadata` can be any of the others). Every database backend stores
> waveforms natively, so HDF5 is optional. Archived data is read back and
> applied to PVs with `paras-archive` and `paras-archive-service`
> (`../tools/masar/README.md`); `paras-archive migrate` copies an existing
> hybrid HDF5 + MongoDB archive into PostgreSQL or Redis. The rest of this
> guide describes the hybrid layout, which is unchanged.

# 1. Introduction

The PARAS Archiver is a data acquisition and archival component of the PARAS accelerator control framework.

Its purpose is to acquire process variable (PV) data from EPICS IOCs and persist it in an efficient, recoverable and queryable format.

Accelerator control systems generate different categories of data:

- Scalar measurements such as temperatures, pressures and RF power.
- Binary and digital status information.
- Strings and operational messages.
- Structured records containing multiple fields.
- Large numerical waveforms from BPMs, ADCs, oscilloscopes and diagnostic systems.

These data types have different storage requirements.

PARAS uses a hybrid storage architecture:

- **MongoDB:** scalar values, strings, structured records and event metadata.
- **HDF5:** numerical waveform samples.

The separation avoids storing large waveform arrays in MongoDB and provides an appendable, structured HDF5 archive for high-volume diagnostic data.

# 2. Architecture

## 2.1 Logical architecture

The archiver consists of the following functional layers:

1. Configuration manager
2. PV connection manager
3. EPICS acquisition interface
4. Event and value processing
5. Data classification and serialization
6. Storage writer
7. MongoDB backend
8. HDF5 waveform backend
9. Spool and replay subsystem

### Architecture diagram


              EPICS IOC DATABASE
                      |
             +--------+--------+
             |                 |
          PVA Client        CA Client
             |                 |
             +--------+--------+
                      |
              PV Connection Manager
                      |
              Acquisition Engine
                      |
             Event / Value Processor
                      |
              Data Classification
                      |
                Writer Queue
                      |
              Hybrid Storage Layer
                      |
              +-------+-------+
              |               |
         MongoDB Backend   HDF5 Backend
              |               |
         scalar_values    Waveform Archive
              |               |
         MongoDB Server    Appendable-v3
              |               |
              +-------+-------+
                      |
              Persistent Storage

              Spool / Replay
              (failure handling)
```

## 2.2 Functional responsibilities

| Component | Responsibility |
|---|---|
| Configuration manager | Reads PV names, protocols, acquisition modes and storage settings |
| Connection manager | Establishes and monitors PV connections |
| Acquisition engine | Receives monitor events and executes periodic scans |
| Event processor | Converts acquired data into archiver events |
| Classification layer | Identifies scalar, structured and waveform data |
| Writer queue | Buffers events before storage |
| MongoDB backend | Persists scalar and structured event documents |
| HDF5 backend | Persists numerical waveform samples |
| Spool subsystem | Retains pending data when normal storage fails |
| Replay subsystem | Retries pending storage operations |

# 3. Storage Architecture

## 3.1 MongoDB storage

MongoDB is used for scalar and structured data.

Example database:

```text
Database: paras_archive
Collection: scalar_values
```

An example connection event:

```javascript
{
    t: ISODate("2026-11-14T13:46:16.389Z"),
    meta: {
        archiver: "paras-ioc-15pv-split",
        protocol: "pva",
        pv: "MOTOR:AXIS1"
    },
    received: ISODate("2026-11-14T13:46:16.389Z"),
    event: "connected",
    time_source: "received"
}
```

An example scalar value event:

```javascript
{
    t: ISODate("2026-11-14T13:46:16.389Z"),
    meta: {
        archiver: "paras-ioc-15pv-split",
        protocol: "pva",
        pv: "TEST:AI"
    },
    event: "value",
    value: 12.5
}
```

MongoDB supports:

- Time-based queries.
- PV-based queries.
- Operational event history.
- Scalar value retrieval.
- Structured document retrieval.

## 3.2 HDF5 waveform storage

HDF5 is used for numerical waveform arrays.

The archive is organized by PV name and waveform length.

Example:

```text
waveforms_split_v3.h5
|
+-- waveforms
    |
    +-- TEST%3AWAVEFORM
        |
        +-- length_2048
            |
            +-- acquisition
            +-- alarm_severity
            +-- alarm_status
            +-- commit
            +-- event_id
            +-- sample_count
            +-- samples
            +-- sequence
            +-- timestamp_ns
```

The HDF5 datasets have the following responsibilities:

| Dataset | Description |
|---|---|
| acquisition | Acquisition mode identifier (0 monitor, 1 scan) |
| alarm_severity | Alarm severity of the reading, 0..3 (-1: not recorded, rows written before 2.17.2) |
| alarm_status | EPICS alarm condition of the reading (-1: not recorded) |
| commit | Row commit marker |
| event_id | Unique event identifier |
| sample_count | Number of valid samples |
| samples | Numerical waveform data |
| sequence | Sequential row number |
| timestamp_ns | Event timestamp in nanoseconds |

The samples dataset uses 64-bit floating-point storage (`H5T_IEEE_F64LE`).

The alarm columns were added in 2.17.2. A file written earlier gets them automatically the first time the archiver opens it; its existing rows read -1.

The datasets are extensible along the row dimension.

Example dimensions:

```text
samples:      (1, 2048)
sequence:     (1)
commit:       (1)
sample_count: (1)
```

## 3.3 HDF5 appendable-v3 commit mechanism

Appendable-v3 uses a commit marker to distinguish complete rows from incomplete rows.

The intended write sequence is:

1. Reserve a new row.
2. Write the commit marker as zero.
3. Write waveform samples and associated metadata.
4. Flush the HDF5 file.
5. Set the commit marker to one.
6. Flush again.
7. Advance the sequence number.

Conceptually:


             New waveform event
                     |
              Allocate row N
                     |
              commit[N] = 0
                     |
             Write sample data
                     |
             Write row metadata
                     |
                 HDF5 flush
                     |
              commit[N] = 1
                     |
                 HDF5 flush
                     |
              Row committed
```

On recovery, the implementation checks the common dataset extent and identifies the contiguous committed prefix. Incomplete trailing rows can be truncated.

**Important:** HDF5 flush operations provide library-level flushing, but do not by themselves guarantee power-loss durability equivalent to an operating-system `fsync`.

# 4. Storage Rules

The storage rules are central to the PARAS hybrid architecture.

## 4.1 General rules

| Data category | Storage destination |
|---|---|
| Integer scalar | MongoDB |
| Floating-point scalar | MongoDB |
| Boolean or binary status | MongoDB |
| String | MongoDB |
| Structured PV | MongoDB |
| Numerical waveform array | HDF5 |
| Waveform samples | HDF5 only |

## 4.2 Waveform storage rule

The current hybrid storage implementation classifies numerical arrays containing more than one numeric element as waveforms.

Conceptually:

```cpp
if (is_numeric_array(value) && value.size() > 1)
{
    write_waveform_to_hdf5(value);
}
else
{
    write_value_to_mongodb(value);
}
```

This is a conceptual representation of the rule, not a replacement for the actual implementation.

The waveform samples must not be copied into MongoDB.

By default (split storage) MongoDB also receives no waveform-reference metadata: the waveform's time, acquisition and alarm severity/status are HDF5 columns of its row. `storage.waveform_references: true` adds a small reference document per waveform to MongoDB (see 4.4).

## 4.3 Structured data rule

Structured PV values should be serialized into MongoDB documents.

Examples include records containing:

- Multiple named fields.
- Enumerated values.
- Nested structures.
- Operational status information.

A structured value should not be treated as a numerical waveform merely because it contains multiple fields.

## 4.4 No waveform duplication

The following is the desired policy:

```text
Waveform PV
    |
    +---- HDF5: numerical samples
    |
    +---- MongoDB: no waveform samples
    |
    +---- MongoDB: no waveform reference metadata
```

This is the default. The alternative, a hybrid-reference architecture in which MongoDB also stores an HDF5 file path, group and row reference per waveform, is available with `"waveform_references": true` in `storage`; the reference document carries the reading's time, acquisition and alarm, but never the samples.

# 5. Acquisition Modes

The PV configuration supports three acquisition modes.

## 5.1 Monitor mode

The archiver subscribes to PV monitor updates.

```json
{
    "name": "TEST:AI",
    "protocol": "pva",
    "mode": "monitor"
}
```

Characteristics:

- Receives updates when the IOC publishes changes.
- Suitable for continuously changing measurements.
- Avoids unnecessary periodic polling.
- Acquisition frequency depends on the IOC and monitor configuration.

Typical applications:

- Temperature.
- Pressure.
- RF power.
- Machine status.
- BPM measurements.

## 5.2 Scan mode

The archiver periodically reads a PV.

```json
{
    "name": "TEST:AI",
    "protocol": "pva",
    "mode": "scan",
    "period": 1.0
}
```

Characteristics:

- Reads the PV at a configured interval.
- Provides a predictable sampling schedule.
- Suitable for slow-changing measurements.
- Sampling interval must be selected according to the physical process.

## 5.3 Both mode

The archiver combines monitor and periodic scan acquisition.

```json
{
    "name": "TEST:WAVEFORM",
    "protocol": "pva",
    "mode": "both",
    "period": 0.1
}
```

Characteristics:

- Receives monitor updates.
- Also performs periodic reads.
- Can be useful when both event-driven and periodic acquisition are required.

Care must be taken to avoid unnecessary duplicate acquisition.

A scan of an unchanged PV carries the same IOC time stamp as the monitor update before it, so equal neighbouring time stamps are expected in this mode. A deadband applies to the monitor updates only: the scan readings are the regular baseline and are always stored.

## 5.4 Deadband

A deadband can be configured to reduce unnecessary storage of small value changes.

Example:

```json
{
    "name": "TEST:AI",
    "protocol": "pva",
    "mode": "monitor",
    "deadband": 0.01
}
```

The deadband applies to numeric scalars: a reading is stored when it differs from the last stored one by at least the deadband, or when the alarm severity changes. Arrays, strings and structures are always stored. In mode `both` it filters the monitor updates only.

# 6. PV Configuration

The archiver configuration defines:

- Archiver name.
- Default protocol.
- Storage type.
- MongoDB connection.
- HDF5 filename.
- Spool directory.
- Batch size.
- Flush interval.
- PV list.

Example configuration structure:

```json
{
    "name": "paras-ioc-15pv-split",
    "default_protocol": "pva",
    "storage": {
        "type": "hybrid",
        "uri": "mongodb://localhost:27017",
        "database": "paras_archive",
        "collection": "scalar_values",
        "spool_directory": "/var/lib/paras-archiver/spool",
        "waveform_file": "/var/lib/paras-archiver/waveforms_split_v3.h5",
        "batch_size": 100,
        "flush_seconds": 1.0
    },
    "pvs": [
        {"name": "MOTOR:AXIS1"},
        {"name": "TEST:AI"},
        {"name": "TEST:AO"},
        {"name": "TEST:ARRAY"},
        {"name": "TEST:ARRAYGEN"},
        {"name": "TEST:BI"},
        {"name": "TEST:BO"},
        {"name": "TEST:LONGIN"},
        {"name": "TEST:LONGOUT"},
        {"name": "TEST:NESTED"},
        {"name": "TEST:READING"},
        {"name": "TEST:STRINGIN"},
        {"name": "TEST:STRINGOUT"},
        {"name": "TEST:STRUCT"},
        {"name": "TEST:WAVEFORM"}
    ]
}
```

The example above uses the 15 PV names from the verified IOC test. Explicit acquisition modes and deadbands can be added when required.

# 7. Getting Started

## 7.1 Prerequisites

The following components are required:

- Linux host.
- PARAS Archiver executable.
- EPICS PVA client support.
- MongoDB server.
- MongoDB C++ driver.
- HDF5 development libraries.
- HDF5 command-line utilities.
- Python with `h5py` for optional validation.

The tested MongoDB C++ driver version is:

```text
mongocxx 3.11.1
```

## 7.2 Check MongoDB

Check the service:

```bash
sudo systemctl status mongod
```

Check the MongoDB shell:

```bash
mongosh
```

Create or select the archive database:

```javascript
use paras_archive
```

The archiver should create or use the configured collection.

## 7.3 Create storage directories

```bash
sudo mkdir -p /var/lib/paras-archiver/spool
sudo mkdir -p /var/lib/paras-archiver
```

Set ownership for the user running the archiver:

```bash
sudo chown -R sandy:sandy /var/lib/paras-archiver
```

Replace `sandy` with the actual service account where necessary.

## 7.4 Validate the configuration

Check JSON syntax:

```bash
python3 -m json.tool archiver-split-storage-15pv.json
```

Confirm that the IOC is running and that the configured PVs are available.

## 7.5 Start the archiver

Use the executable's supported configuration argument.

For example, if the executable accepts a configuration filename:

```bash
./paras-archiver archiver-split-storage-15pv.json
```

Use the actual invocation supported by the installed PARAS build.

## 7.6 Check runtime status

The test deployment reported:

```text
paras-archiver paras-ioc-15pv-split:
15 PVs to hybrid
(HDF5 appendable-v3
 /var/lib/paras-archiver/waveforms_split_v3.h5;
 MongoDB mongodb://localhost:27017
 paras_archive.scalar_values
 (mongocxx 3.11.1))
(spool: /var/lib/paras-archiver/spool)

connected 15/15
received 15
stored 30
filtered 0
spooled 0
replayed 0
dropped 0
queued 0
spool files 0
```

This confirms the reported connection and initial storage counters for the test run.

# 8. Data Verification

## 8.1 MongoDB verification

Connect:

```bash
mongosh paras_archive
```

Count stored documents:

```javascript
db.scalar_values.countDocuments()
```

Count events:

```javascript
db.scalar_values.aggregate([
    {
        $group: {
            _id: "$event",
            count: {$sum: 1}
        }
    }
])
```

Inspect scalar values:

```javascript
db.scalar_values.find(
    {event: "value"},
    {
        _id: 0,
        "meta.pv": 1,
        value: 1,
        event: 1
    }
).limit(20).pretty()
```

Check that no waveform references are stored:

```javascript
db.scalar_values.countDocuments({
    waveform: {$exists: true}
})
```

Check that no array-valued waveform samples are stored:

```javascript
db.scalar_values.countDocuments({
    value: {$type: "array"}
})
```

With split storage (the default) both counts should be zero. With `waveform_references: true` the first count equals the number of committed HDF5 rows (more after a spool replay, which repeats references to existing rows) and the second stays zero.

## 8.2 HDF5 verification

Inspect the archive:

```bash
h5ls -r /var/lib/paras-archiver/waveforms_split_v3.h5
```

Inspect the commit dataset:

```bash
h5dump \
  -d /waveforms/TEST%3AWAVEFORM/length_2048/commit \
  /var/lib/paras-archiver/waveforms_split_v3.h5
```

Inspect sample count:

```bash
h5dump \
  -d /waveforms/TEST%3AWAVEFORM/length_2048/sample_count \
  /var/lib/paras-archiver/waveforms_split_v3.h5
```

Inspect sequence:

```bash
h5dump \
  -d /waveforms/TEST%3AWAVEFORM/length_2048/sequence \
  /var/lib/paras-archiver/waveforms_split_v3.h5
```

Inspect the first ten samples:

```bash
h5dump \
  -d /waveforms/TEST%3AWAVEFORM/length_2048/samples \
  -s 0,0 -c 1,10 \
  /var/lib/paras-archiver/waveforms_split_v3.h5
```

## 8.3 Python validation

```python
import h5py

filename = "/var/lib/paras-archiver/waveforms_split_v3.h5"
group = "/waveforms/TEST%3AWAVEFORM/length_2048"

with h5py.File(filename, "r") as h5:
    samples = h5[group + "/samples"][:]
    sequence = h5[group + "/sequence"][:]
    commit = h5[group + "/commit"][:]
    count = h5[group + "/sample_count"][:]

    print("Waveform dimensions:", samples.shape)
    print("Sequence:", sequence)
    print("Commit:", commit)
    print("Sample count:", count)

    assert samples.shape[1] == 2048
    assert len(sequence) == len(commit)
    assert all(commit == 1)

    print("HDF5 validation successful")
```

# 9. Spooling and Replay

The spool subsystem provides a fallback when the normal storage path cannot complete a write.

The intended operational flow is:

```text
Acquisition
    |
    v
Writer Queue
    |
    v
Storage Write
    |
    +---- Success ---> Complete
    |
    +---- Failure ---> Spool
                         |
                         v
                    Replay Worker
                         |
                         v
                    Retry Storage
```

Important operational counters:

| Counter | Meaning |
|---|---|
| received | Events received from acquisition |
| stored | Events/storage operations reported as stored |
| filtered | Events suppressed by filtering |
| spooled | Events written to spool |
| replayed | Events successfully replayed |
| dropped | Events discarded |
| queued | Events waiting for processing |

The exact counter semantics should be checked against the implementation.

The spool and replay mechanism should be tested with both MongoDB and HDF5 failures.

# 10. Operational Modes and Recommended Applications

| Application | Acquisition mode | Storage |
|---|---|---|
| Temperature monitoring | Monitor or scan | MongoDB |
| Pressure monitoring | Monitor or scan | MongoDB |
| RF power monitoring | Monitor | MongoDB |
| Interlock status | Monitor | MongoDB |
| Machine state | Monitor | MongoDB |
| BPM waveform | Monitor or scan | HDF5 |
| ADC waveform | Monitor or scan | HDF5 |
| Oscilloscope data | Monitor or scan | HDF5 |
| Beam diagnostic arrays | Monitor or scan | HDF5 |

Acquisition rates should be selected according to the instrument's actual update rate and storage bandwidth.

# 11. Testing and Validation Plan

The initial 15-PV test has established:

- 15/15 PVA connections.
- Scalar and structured value events in MongoDB.
- No waveform-reference fields in MongoDB in the inspected test.
- A waveform dataset in HDF5.
- A 2048-point waveform row.
- Sequence number zero.
- Commit marker one.
- Readable floating-point samples.

Further validation is required for production deployment.

## 11.1 Sustained acquisition

Run the archiver for an extended period.

Verify:

- HDF5 row count increases.
- Sequence numbers are continuous.
- All committed rows have marker one.
- MongoDB values continue to arrive.
- Queue size remains controlled.

## 11.2 Restart test

1. Stop the archiver normally.
2. Record the final HDF5 row count.
3. Restart the archiver using the same configuration.
4. Confirm that the existing archive is opened correctly.
5. Confirm that new rows append after existing rows.

## 11.3 Crash recovery test

Perform this test only on a copy of the archive.

1. Copy the HDF5 file.
2. Simulate an interrupted write or incomplete trailing row.
3. Restart the storage component.
4. Verify that recovery identifies the committed prefix.
5. Verify that incomplete trailing rows are removed.
6. Verify that the next sequence number is correct.

## 11.4 Spool replay test

1. Stop or isolate the MongoDB service in a controlled test environment.
2. Generate PV events.
3. Confirm that the spool counter increases.
4. Restore MongoDB.
5. Confirm replay.
6. Check that replay does not create duplicate archive events.

## 11.5 Long-duration test

For accelerator deployment, perform a long-duration test using representative waveform sizes and acquisition rates.

Measure:

- Events per second.
- Waveform samples per second.
- HDF5 write throughput.
- MongoDB write latency.
- Queue occupancy.
- Spool growth.
- CPU utilization.
- Memory utilization.
- Disk utilization.

# 12. Production Deployment Recommendations

Before using the archiver for accelerator operations:

1. Run the archiver under a dedicated Linux service account.
2. Use a dedicated persistent filesystem for HDF5 and spool files.
3. Monitor available disk space.
4. Define archive retention and backup policies.
5. Use separate test and production configurations.
6. Validate the IOC PV list before deployment.
7. Establish waveform acquisition rates and maximum sample counts.
8. Test recovery and replay under controlled failure conditions.
9. Monitor queue and dropped-event counters.
10. Document the archive file naming and rotation policy.

For high-rate BPM and ADC acquisition, storage performance should be benchmarked using representative waveform sizes and event frequencies.

# 13. Current Implementation Status

The following reflects the observed 15-PV test, rather than a claim of full production qualification.

| Feature | Current evidence |
|---|---|
| PVA connectivity | 15/15 connected |
| MongoDB connection | Successful |
| MongoDB scalar events | Observed |
| Structured events | Events observed; payload inspection still required |
| HDF5 waveform storage | Verified |
| Appendable-v3 datasets | Verified |
| Commit marker | Verified as 1 |
| Waveform sample count | Verified as 2048 |
| Sequence number | Verified as 0 |
| Waveform references in MongoDB | Zero in inspected collection |
| Sustained append | Pending |
| Restart recovery | Pending |
| Crash recovery | Pending |
| Spool replay under failure | Pending |
| Production performance qualification | Pending |

# 14. Conclusion

The PARAS Archiver provides a hybrid data archival architecture for accelerator control and diagnostics.

Its separation of scalar/structured information from numerical waveform data provides:

- Efficient waveform storage using HDF5.
- Queryable operational and scalar data using MongoDB.
- Appendable waveform datasets.
- Commit-marker-based recovery support.
- A spool/replay mechanism for storage failure handling.

The initial 15-PV test has demonstrated successful PVA connections, MongoDB value-event storage and committed 2048-point waveform storage in HDF5 appendable-v3.

The next development milestone is sustained acquisition, restart validation, crash recovery and performance qualification under representative accelerator operating conditions.

**PARAS Archiver — Hybrid, Appendable and Recovery-Oriented Accelerator Data Archiving.**
