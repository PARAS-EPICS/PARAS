<p align="center"><img src="../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS Archiver — Operator Runbook

**System:** PARAS Hybrid Archiver  
**Configuration:** paras-ioc-15pv-split  
**Database:** paras_archive  
**Collection:** scalar_values  
**HDF5 archive:** /var/lib/paras-archiver/waveforms_split_v3.h5  
**Spool directory:** /var/lib/paras-archiver/spool

---

## 1. Purpose

This runbook describes routine startup, shutdown, monitoring, verification, backup and recovery procedures for the PARAS Archiver.

The storage architecture is:

- MongoDB for scalar and structured PV events.
- HDF5 appendable-v3 for numeric waveform samples.
- Spool/replay for handling storage failures.

## 2. Pre-startup checks

### 2.1 Check MongoDB

```bash
sudo systemctl status mongod
```

If stopped:

```bash
sudo systemctl start mongod
```

Check connectivity:

```bash
mongosh mongodb://localhost:27017/paras_archive \
  --eval 'db.runCommand({ping:1})'
```

### 2.2 Check directories

```bash
ls -ld /var/lib/paras-archiver
ls -ld /var/lib/paras-archiver/spool
```

Check disk capacity:

```bash
df -h /var/lib/paras-archiver
```

### 2.3 Check IOC connectivity

Confirm that the IOC is running and the configured PVs are available through the selected EPICS protocol.

The current test configuration contains 15 PVs.

## 3. Starting the archiver

Navigate to the PARAS installation:

```bash
cd ~/PARAS-waveform-test/PARAS-2.17.2
```

Activate the virtual environment if required:

```bash
source .venv/bin/activate
```

Start the archiver using the executable's supported configuration argument:

```bash
./paras-archiver archiver-split-storage-15pv.json
```

Use the actual executable path and configuration filename of the deployed installation.

## 4. Runtime monitoring

Monitor the archiver's status output.

Important counters:

| Counter | Meaning |
|---|---|
| connected | Successfully connected PVs |
| received | Acquired events |
| stored | Storage operations/events reported as stored |
| filtered | Filtered events |
| spooled | Events written to spool |
| replayed | Events successfully replayed |
| dropped | Dropped events |
| queued | Pending writer queue entries |
| spool files | Pending spool files |

### Normal operating condition

The initial test reported:

```text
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

These values describe the initial test snapshot, not fixed production thresholds.

### Warning conditions

Investigate if:

- Connected PV count falls below the configured total.
- Dropped count increases.
- Queue size grows continuously.
- Spool files accumulate.
- Storage errors appear.
- HDF5 file size stops growing when waveform events are expected.

## 5. MongoDB monitoring

Connect:

```bash
mongosh paras_archive
```

Count documents:

```javascript
db.scalar_values.countDocuments()
```

Check event distribution:

```javascript
db.scalar_values.aggregate([
  {$group: {
    _id: "$event",
    count: {$sum: 1}
  }}
])
```

Inspect latest events:

```javascript
db.scalar_values.find()
  .sort({t: -1})
  .limit(10)
  .pretty()
```

Check for waveform references:

```javascript
db.scalar_values.countDocuments({
  waveform: {$exists: true}
})
```

Check for array-valued samples:

```javascript
db.scalar_values.countDocuments({
  value: {$type: "array"}
})
```

With split storage (the default) these last two counts should be zero. With `"waveform_references": true` the first count equals the number of committed HDF5 rows.

The same checks, plus HDF5 and disk, in one command:

```bash
tools/paras_archiver_healthcheck.py --collection scalar_values \
    --hdf5 /var/lib/paras-archiver/waveforms_split_v3.h5
tools/paras_waveform_inspect.py /var/lib/paras-archiver/waveforms_split_v3.h5 TEST:WAVEFORM
```

## 6. HDF5 monitoring

Check archive structure:

```bash
h5ls -r /var/lib/paras-archiver/waveforms_split_v3.h5
```

The expected waveform group for the current test is:

```text
/waveforms/TEST%3AWAVEFORM/length_2048
```

Check the number of rows and commit markers:

```bash
python3 - <<'PY'
import h5py

filename = "/var/lib/paras-archiver/waveforms_split_v3.h5"
group = "/waveforms/TEST%3AWAVEFORM/length_2048"

with h5py.File(filename, "r") as h:
    for name in ("samples", "sequence", "commit", "sample_count"):
        d = h[group + "/" + name]
        print(name, d.shape)

    seq = h[group + "/sequence"][:]
    commit = h[group + "/commit"][:]

    print("Rows:", len(seq))
    print("Committed:", int((commit == 1).sum()))
    print("Uncommitted:", int((commit == 0).sum()))
    print("Sequence:", seq.tolist())
PY
```

For a fully committed archive, all valid rows should have commit marker 1.

## 7. Normal shutdown

Stop the archiver using its supported shutdown procedure.

If it is running interactively, use:

```text
Ctrl+C
```

Wait for the process to exit and confirm that pending writes have been flushed.

Do not terminate the process with `kill -9` during normal shutdown.

## 8. Restart procedure

1. Confirm the previous process has stopped.
2. Confirm MongoDB is available.
3. Check the HDF5 file and spool directory.
4. Start the archiver with the same configuration.
5. Confirm all PVs reconnect.
6. Confirm new waveform rows append.
7. Check that sequence numbers continue correctly.

Do not delete or recreate the HDF5 archive as part of a routine restart.

## 9. Backup procedure

Stop the archiver cleanly before taking a simple filesystem copy of the active HDF5 file.

Example:

```bash
sudo mkdir -p /var/backups/paras-archiver

cp /var/lib/paras-archiver/waveforms_split_v3.h5 \
   /var/backups/paras-archiver/waveforms_$(date +%Y%m%d_%H%M%S).h5
```

For MongoDB backup:

```bash
mongodump \
  --uri="mongodb://localhost:27017/paras_archive" \
  --out="/var/backups/paras-archiver/mongodb_$(date +%Y%m%d_%H%M%S)"
```

Preserve the spool directory as well, especially if pending events exist.

For online backups, use a coordinated backup mechanism appropriate to the MongoDB and HDF5 versions and their consistency requirements.

## 10. Recovery procedure

### 10.1 HDF5 recovery

The appendable-v3 implementation uses commit markers.

The recovery procedure identifies the contiguous committed prefix and truncates incomplete trailing rows.

Before attempting recovery:

1. Stop the archiver.
2. Preserve a backup of the HDF5 file.
3. Verify the file is readable.
4. Restart using the supported appendable-v3 recovery implementation.
5. Inspect dataset extents, commit markers and sequence numbers.

Never experiment with recovery on the only copy of a production archive.

### 10.2 MongoDB recovery

Check MongoDB service status:

```bash
sudo systemctl status mongod
```

Check the database:

```bash
mongosh paras_archive \
  --eval 'db.scalar_values.countDocuments()'
```

If restoring a backup, use the appropriate `mongorestore` command and validate the restored collection before restarting production acquisition.

### 10.3 Spool replay

If the storage backend becomes unavailable:

1. Check the archiver error messages.
2. Check the spool directory.
3. Restore the failed backend.
4. Allow the archiver's replay mechanism to process pending files.
5. Verify that spool count decreases.
6. Check that replayed events are not duplicated.

Do not manually delete pending spool files.

## 11. Troubleshooting

| Problem | Initial investigation |
|---|---|
| PV disconnected | Check IOC and network connectivity |
| MongoDB unavailable | Check `mongod` service and connection URI |
| HDF5 file not growing | Check waveform acquisition and storage errors |
| Commit marker zero | Investigate interrupted or incomplete write |
| Queue continuously growing | Investigate storage throughput and writer errors |
| Spool files accumulating | Check MongoDB/HDF5 availability and replay status |
| Sequence discontinuity | Preserve archive and investigate recovery/indexing |
| Duplicate events | Check event ID generation and replay deduplication |

## 12. Operational safety

- Never remove an active HDF5 file.
- Never delete spool files without confirming successful replay or authorized disposition.
- Never perform crash-recovery experiments on production archives.
- Keep backups before modifying storage files.
- Monitor disk usage and queue growth.
- Validate PV connectivity after IOC restarts.
- Verify the archive after every recovery operation.

## 13. Production qualification checklist

- [ ] All configured PVs connect.
- [ ] Scalar events are stored in MongoDB.
- [ ] Structured values are serialized correctly.
- [ ] Waveform samples are stored in HDF5.
- [ ] MongoDB has no waveform samples or references.
- [ ] Commit markers are correct.
- [ ] Sequence numbers are continuous.
- [ ] Sustained acquisition test passes.
- [ ] Normal restart test passes.
- [ ] Controlled crash-recovery test passes.
- [ ] Spool replay test passes.
- [ ] Backup and restore test passes.
- [ ] Disk and performance monitoring are operational.

---

**PARAS Archiver Operations**

The operator should consider the system production-ready only after the sustained acquisition, restart, crash-recovery, spool replay and backup/restore tests have been completed successfully.
