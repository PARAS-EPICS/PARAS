<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# EPICS IOC semantics in PARAS

This release closes the gaps against EPICS listed in the architecture review.
`tests/EpicsSemanticsTest.cpp` covers each item below (`make test-epics-semantics`).

## 1. Initialization order (`PARASIOC::loadRecords`)

`loadRecords()` follows the EPICS `iocInit` order:

1. `RecordSupport::init()` (RSET init) once for every registered record support.
2. `DeviceSupport::init(0)` (DSET init) once for every device support mapped in
   the DBD.
3. Pass 0: create every record and call `RecordSupport::initRecord(record, 0)`.
4. Resolve forward links (FLNK) between the records.
5. Pass 1, for every record:
   - `RecordSupport::initRecord(record, 1)`;
   - `DeviceSupport::initRecord()`;
   - for `SCAN "I/O Intr"` records, `getIoIntInfo(0, ...)`.
6. `DeviceSupport::init(1)`.
7. Add every record to `PVDatabase` and register its scanning.

How failures are handled:

- **Any failure** stops the load. Records not yet added are destroyed.
- **Second load:** a second `loadRecords()` call does not repeat RSET init or
  DSET init.
- **Single records:** `initializeRecord()` still initializes one record on its
  own, for tests and tools.

**Breaking change for custom device support:**

- `init()` is now `init(int after)`.
- `getIoIntInfo(PVRecord&)` is now
  `getIoIntInfo(int cmd, PVRecord&, void* priv, paras::IoScanList*& list)`.

## 2. Forward links (FLNK)

- **Syntax.** `field(FLNK, "OTHER")` or `"OTHER.PROC"`, optionally followed by
  `PP`, `NPP`, `MS`, `NMS`, `MSS` or `MSI` (accepted and ignored on a
  forward link, as in EPICS).
- **Rejected forms:**
  - `CA`, `CP` and `CPP`: links to records in other IOCs (CA links) are not
    implemented, and CP/CPP (process on a source's monitor) mean nothing on a
    forward link;
  - fields other than `PROC`;
  - unknown targets.
- **When the target runs.** After a record is processed (by any scan, by `dbtr`,
  or by a PUT), its FLNK target is processed if the target's SCAN is `Passive`.
  As in EPICS, this happens whether or not the source record's processing
  succeeded.
- **Loops.** A record already processed in the same chain is skipped, so loops
  and self-links end. This plays the role of EPICS PACT. Chains longer than 64
  records are cut off.
- **Monitors.** Every forwarded record publishes its own monitor update.

## 3. SCAN "I/O Intr"

Device support with interrupt-driven input does three things:

1. It creates a `paras::IoScanList` per interrupt source, kept for the life of
   the program.
2. It returns that list from `getIoIntInfo()`.
3. When the source fires, it calls `paras::scanIoRequest(list)`. From an
   interrupt handler it calls `paras::scanIoRequestFromIsr(list)` instead.

```cpp
class DevAdcIntr : public DeviceSupport {
public:
    long getIoIntInfo(int cmd, PVRecord&, void*, paras::IoScanList*& list) override {
        list = (cmd == 0) ? &adcReady_ : 0;
        return 0;
    }
    void onAdcInterrupt() { paras::scanIoRequestFromIsr(&adcReady_); }  // ISR
    // read(), initRecord(), ... as usual
private:
    paras::IoScanList adcReady_{"ADC ready"};
};
```

How requests are handled:

- **No work in the caller.** A request only sets an atomic flag and wakes the
  `PARASIoScan` task; records are processed there, never in the ISR.
- **Coalescing.** Requests that arrive before the list has been processed
  become one processing pass.
- **ISR safety.** On FreeRTOS, `scanIoRequestFromIsr()` uses
  `xSemaphoreGiveFromISR()` followed by `portYIELD_FROM_ISR()`.
- **No support means an error.** A record with `SCAN "I/O Intr"` whose device
  support does not implement `getIoIntInfo()` fails at initialization.

## 4. SCAN "Event"

- **Declaring.** `field(SCAN, "Event")` with `field(EVNT, "name")`. EVNT is
  required.
- **Posting.** `PARASIOC::postEvent("name")`, or the shell command
  `postEvent name`, processes every record listening to that event on the
  `PARASIoScan` task. It returns false if no record listens. Event names may
  be numbers (`10`) or names (`BEAM_ON`); `tests/db/paras_full_check.db` has both.
  PARAS has no `event` record type: a record cannot post an event.

## 5. SCAN parsing

- **Accepted values:**
  - `Passive`;
  - `I/O Intr`;
  - `Event`;
  - intervals such as `.5 second`, `1 second` or `100 ms`.
- **Case and spacing.** Case and spaces are ignored.
- **Number format.** Numbers are parsed in the classic "C" locale (shared with
  the CONSTANT INP parser, now part of the core build). Hex, `inf`, negative
  values and unknown units are rejected.

## 6. Loading databases (`dbLoadRecords`), as EPICS does

- **A record defined twice is one record.** A second `record(TYPE, "NAME")`,
  in the same file or a later one, adds its fields and info items to the
  first (later values win). `record("*", "NAME")` adds fields to an existing
  record of any type. A different type, or `"*"` for a record not defined yet,
  is an error: `record X is a ai; it cannot be redefined as bo`.
- **Field names are checked.** A field the record type does not have stops the
  load: `<file>: record X: ai has no field FOO`. The names are EPICS 7's
  (dbCommon plus the type's own fields, `IOC/EpicsFieldNames.cpp`). PARAS's
  structure types (`structure`, `structureArray`, `ndarray`, ...) are not
  checked: their fields describe the structure. An App record type is checked
  when its module lists its fields (four-argument `module.recordType()`,
  docs/APPS.md).
- **Aliases.** `alias("NAME")` inside a record, or `alias("RECORD", "NAME")`
  after it, gives the record another name, accepted by PVA and CA channels
  and by links; an alias may not be a record's name or another alias.
  `grecord` is read as `record`.
- **Undefined until processed.** A record starts with STAT `UDF` and SEVR from
  its `UDFS` field (INVALID by default), even with `VAL` given, and keeps it
  until it is processed: give setpoints `PINI YES`. A device support that
  reads the device's value at initialization starts the record defined
  (NO_ALARM): DTYP "Driver", StreamDevice `@init`, the Modbus readback, as
  asyn and StreamDevice do in EPICS (docs/TIMESTAMP.md).

## 7. Alarms from links and devices

- **MS links** set a LINK alarm with the source's severity (MSI only when the
  source is INVALID; MSS copies the source's status and message). It is evaluated
  again at every processing: it goes down or clears when the source's does,
  also on a record without alarm limits (docs/DATABASE_LINKS.md).
- **Device alarms** (`DeviceSupport::deviceAlarm()`) are maximized with the
  record's own alarm, as `recGblSetSevr`. The message always starts with the
  condition (`COMM: no connection to ...`; the IOC adds it to a device text
  without it), so CA shows STAT `COMM`, not `SOFT`. An alarm the device
  raised is the device's to change: a new condition or a lower severity
  replaces it, and severity 0 clears it.

## Shell commands (with `PARAS_SHELL=y`)

| Command | Effect |
|---|---|
| `dbtr <record>` | Process the record now (and its forward link), print its value |
| `postEvent <event>` | Post an event to the SCAN "Event" records (number or name, e.g. `postEvent 10`, `postEvent BEAM_ON`) |
| `listRPC` | List the RPC services the IOC serves over PVA (for `pvcall`) and the built-in `server` channel; a CA-only IOC reports that it serves no PVA |
| `dbior [driver]` | Driver reports, as EPICS `dbior`: e.g. `dbior "Modbus TCP"` lists each Modbus connection, its state and counters ([MODBUS.md](MODBUS.md)) |

## Build component

The I/O scan task belongs to the scanner component.

- **`PARAS_SCANNER=y`:** both scan tasks are built:
  - `ScannerService` for periodic records;
  - `IoScanService` for I/O Intr and Event records.
- **`PARAS_SCANNER=n`:** every non-Passive SCAN is rejected at initialization.

`IoScanList` and `scanIoRequest()` are always compiled, so device support links
in any configuration.

## Still different from EPICS

- **Access security.** `.acf` files with UAG, HAG, ASG and RULE, the ASG
  field, asSetFilename and asSetSubstitutions work as in EPICS. Rules with
  INP/CALC, TRAPWRITE and reloading are not implemented yet, and field
  levels are VAL 0, the rest 1 (docs/ACCESS_SECURITY.md).

- **Database links.** Links between records of the same IOC (INP/OUT/DOL/FLNK,
  PP/NPP/CP/CPP, MS/MSS/MSI/NMS) are implemented (docs/DATABASE_LINKS.md); linked
  records update one after the other, not atomically as EPICS lock sets do.
  Links to records of other IOCs (Channel Access links) are not implemented.
- **Scan priorities, no phases.**
  - PRIO LOW/MEDIUM/HIGH (or 0/1/2) is honoured as in EPICS: periodic scans
    and I/O Intr scans each run one task per priority (docs/PRIORITIES.md).
    A request on one I/O scan list wakes every priority with records on it.
  - There is no PHAS ordering.
  - A slow record delays the other records of its scan type and priority,
    unless its device support completes asynchronously (StreamDevice does).
- **Fields not implemented.** SDIS/DISV and TPRO do not exist yet (STAT/SEVR
  are readable field channels and PROC processes the record).
- **PACT, for device support that asks for it.** A device may start its I/O
  and complete later (`kDevicePending`, DeviceSupport.h); the record stays
  active until then, and further scans are skipped. StreamDevice records do
  this. Puts are always completed synchronously. Other device supports'
  `read()` must still finish before it returns.
- **Field channels are CA only.** `REC.FIELD` names (`.PROC`, `.SEVR`, ...)
  are served over Channel Access; the PVA server serves records only, and
  has no `record[process=true]` request option yet.
