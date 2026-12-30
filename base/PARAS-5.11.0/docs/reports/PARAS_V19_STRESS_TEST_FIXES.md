<p align="center"><img src="../images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS V19: fixes from the paras_stress.sh run (2026-10-28)

The Linux stress test (`paras_stress.sh`, 120 s load with 12 monitors, get/put
loops and connection churn against PVAServerDemo) reported three FAILs and two
WARNs. This release fixes the server-side causes.

## 1. Monitor updates after a PUT carried only `value` (FAIL)

**Symptom.** The alarm probe on TEST:AI saw one monitor update per put, but
every update after the initial one contained only `value`. `pvxget` read the
correct alarm severity 156/156 times, so the alarm was computed and stored but
never announced to subscribers. Displays and archivers would keep a stale
timeStamp and miss every HIHI/HIGH/LOW/LOLO transition.

**Cause.** The PUT (0x04) and PUT_GET (0x0C) handlers published the client's
changed set, which names only the fields the client wrote. Record processing
(`PARASIOC::put` → record support, `clearUndefinedAlarm`,
`stampProcessedRecord`) also changes `alarm.*` and `timeStamp.*`; those bits
were never set.

**Fix.**
- `Serialization::buildDiffBitSet(type, before, after, changed)` (new) marks
  every leaf field whose value differs. Doubles are compared bitwise
  (NaN equals NaN; 0.0 and -0.0 differ); structures are never marked.
- PUT and PUT_GET publish the client's bits plus the difference between the
  record before the put and after processing. A put of an unchanged value
  still reports `value`.
- `MonitorOutbox::post()` used to discard a late (out-of-order) post entirely.
  With partial changed sets that could hide a field change when two writers
  race on one record. The late post's value is still dropped, but its changed
  bits are now merged into the pending update, or carried to the next accepted
  one if the newer update was already taken for sending.

Scanner-processed records still publish the full changed set, as before.

## 2. Idle CPU of about 7 % with no clients (WARN)

**Cause.** Measured per record: the CAM1:IMAGE simulation (640x480 USHORT,
SCAN .1 second) took about 2 ms per frame, encoding each pixel separately,
whether or not anybody was subscribed. CAM1:IMAGE:U8 took about 0.4 ms.

**Fix.** `DevNDArraySim` encodes the 256 levels once into a strip and builds
each row with one `memcpy` (each row is the previous one shifted by a level).
The image is identical; NTNDArrayTest now checks it against the original
per-element encoding for every element type and three shapes over 70 frames.

| Record | Before | After |
|---|---|---|
| CAM1:IMAGE (640x480 USHORT) | ~2008 µs | ~244 µs |
| CAM1:IMAGE:U8 (320x240 UCHAR) | ~427 µs | ~42 µs |
| PVAServerDemo idle CPU (this host) | 3.0 % | 0.8 % |

On the VirtualBox VM the stress test measured 7 % idle; expect roughly a
quarter of that.

## 3. TEST:BO put failed 464/464 (FAIL): not a server bug

The error came from pvxput on the client side
(`Unable to assign value from "1" : Unable to assign struct with String`).
PARAS publishes BI/BO as NTEnum with `value` of type ID `enum_t`, as it
should; this pvxput build does not convert a plain number into that
structure. Use `pvxput TEST:BO value.index=1`. `paras_stress.sh` now detects
this and puts `value.index`.

## 4. Diagnostics

Linux threads are now named like the RTOS tasks (`PARASScan`, `PARASIoScan`,
`PVAUdpRx`, `PVATcpAccept`, `PVABeacon`, `PVAClient`, `PVAMonitorTx`,
`PARASShell`), so `top -H`, `ps -L`, gdb and the stress script's per-phase
thread snapshots show which task uses CPU. RTOS task names and stack sizes are
unchanged (the scanner, UDP and TCP tasks pass stack 0, which is the same
default the unnamed overload used).

## Known issue, not changed in this release

When a scanner cycle overruns, the periodic timer skips the missed ticks on
all four OSALs (Linux skips them explicitly; FreeRTOS, uC/OS-III and RTEMS use
a binary semaphore). `ScannerService` counts ticks, so SCAN periods stretch
under load: the stress test measured CAM1:PROFILE:DOUBLE at 8.5 Hz instead of
10 Hz. The faster simulation makes overruns much rarer, but the fix belongs in
the timer interface (report missed expirations) and must be made and tested
on every OS.

## Tests

- New `MonitorChangedSetTest` (`make test-monitor-changed-set`, part of
  `make test`): diff bitset semantics; outbox keeps late-post bits; through
  PVAConnection, a plain PUT and a PUT_GET produce monitor events that name
  value, alarm and timeStamp but not unchanged fields. It fails against V18.
- `NTNDArrayTest` section 7: simulation pattern equals the reference
  encoding for 10 element types x 3 shapes x 70 frames.
- `make OS=LINUX test`: all 22 tests pass. `make check-configs`: default,
  minimal and all-off configurations build.
- Not built here: FreeRTOS, uC/OS-III and RTEMS targets. The OS-specific
  edits are Linux-only (thread naming); the shared code changes are portable
  C++11.
