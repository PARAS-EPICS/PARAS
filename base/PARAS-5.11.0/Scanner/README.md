<p align="center"><img src="../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS Scanner — first implementation step

`ScannerService` is a protocol-independent periodic scheduler built on the OSAL
waitable timer and task APIs. It currently supports periodic callbacks only.

## API

```cpp
paras::ScannerService scanner(10); // 10 ms base tick
scanner.registerPeriodic("MY:PV", 100, []() {
    // Call PARAS IOC record-processing API here.
});
scanner.start();
// ... later ...
scanner.stop();
scanner.unregister("MY:PV");
```

- `periodMs` is rounded up to the nearest multiple of the configured base tick.
- Callbacks run in the scanner worker task, never in the OSAL timer callback.
- The scanner registry lock is not held while callbacks execute.
- Duplicate names and zero periods are rejected.
- Stop the scanner before destroying objects referenced by callbacks.
- This initial step does not parse database `SCAN` fields or auto-register records.
  IOC/record integration and named EPICS-style scan groups are the next step.
- Callback duration is currently synchronous; a slow callback delays other due
  callbacks. Overrun accounting and priority-separated scan groups are future work.

## Test

```bash
make OS=LINUX test-scanner
make OS=LINUX test
```

FreeRTOS uses `OSALTimerEventFreeRTOS.cpp` and `OSALTaskFreeRTOS.cpp`. The
FreeRTOS target still needs to be compiled and exercised in the project's
configured FreeRTOS+TCP/libslirp environment.


## PARAS IOC integration (V13)

`PARASIOC` reads an optional `SCAN` field while initializing each record.
`Passive` (or an omitted field) means no periodic scan. Positive numeric
intervals such as `0.1 second`, `1 second`, `500 ms`, or `250ms` register a
periodic callback. `Event` and `I/O Intr` are not implemented yet and are
rejected rather than silently treated as passive.

The scanner starts when `PVAServerDemo::start()` succeeds and is stopped before
server shutdown and IOC record destruction. Record addition is startup-only
while the scanner is stopped; dynamic record add/remove is not implemented.
The callback invokes `PARASIOC::processRecord()` outside scanner locks. This
version does not yet publish scanner-originated monitor events to PVA clients;
that requires an IOC-to-PVA update notification path.

Manual Linux smoke test:

```sh
make OS=LINUX all
timeout 2s stdbuf -oL ./build/LINUX/PVAServerDemo tests/db/scanner_test.db
```

Expected log: `Periodic scan registered: TEST:AI every 100 ms`, followed by
repeated `AiRecordSupport::process(TEST:AI)` / device-read messages. There should
be no periodic processing messages for `TEST:PASSIVE`.
