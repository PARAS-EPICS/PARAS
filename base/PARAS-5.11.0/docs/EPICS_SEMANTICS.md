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
  `PP`, `NPP`, `MS`, `NMS`, `MSS` or `MSI` (accepted and ignored).
- **Rejected forms:**
  - `CA`, `CP` and `CPP`, because PARAS has no Channel Access;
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

- **Database links.** Links between records of the same IOC (INP/OUT/DOL/FLNK,
  PP/NPP/CP/CPP, MS/NMS) are implemented (docs/DATABASE_LINKS.md); linked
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
