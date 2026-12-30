<p align="center"><img src="../images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS V17 Alarm + Timestamp Validation

This package combines the shared numeric value-alarm evaluator and IOC timestamp support.

## Alarm regression

Database values for TEST:AI:
- LOLO = 0.0, LLSV = MAJOR
- LOW = 2.0, LSV = MINOR
- HIGH = 8.0, HSV = MINOR
- HIHI = 10.0, HHSV = MAJOR
- HYST = 0.2

After a fresh build and IOC restart, test:

```sh
./pvxput TEST:AI 1.0
./pvxget TEST:AI
./pvxput TEST:AI -1.0
./pvxget TEST:AI
```

The final read must show value=-1, alarm.severity=2, alarm.status=5, alarm.message="LOLO".
The shared evaluator checks HIHI, LOLO, HIGH, LOW in that order and applies hysteresis only to the currently active level.

## Timestamp validation

The IOC stamps records after successful `processOne()` processing and after a successful `PARASIOC::put()`, while the database record is locked. Linux time comes from `clock_gettime(CLOCK_REALTIME)` through OSAL. `TSE=0` (default) means IOC time; `TSE=-2` leaves time to device support.

Build and run focused tests:

```sh
make OS=LINUX test-value-alarm test-timestamp
```

Then run the IOC and check a record after a successful processing event or successful PUT:

```sh
./pvxget TEST:AI
```

For `TSE=0`, `timeStamp.secondsPastEpoch` should be a current non-zero Unix epoch value and `timeStamp.nanoseconds` should be in the range 0..999999999. A record not yet processed may still have timestamp zero. `TSE=-2` is intentionally not overwritten by the IOC.

## Validation status (re-verified)

Earlier versions of this note said the dedicated tests had not been run.
They have now been run from this source tree, from an empty build directory:

- `make OS=LINUX`: builds every target, no compiler warnings.
- `make OS=LINUX test`: 19/19 targets pass, including `ValueAlarmTest`
  (32 checks) and `TimeStampTest`.
- PVA wire test against `PVAServerDemo tests/paras_all_records.db`, using a
  minimal client built from `tools/pva_e2e_client.py` (PUT then full GET):

  | PUT  | severity | status | message  | timeStamp           |
  |-----:|---------:|-------:|----------|---------------------|
  |  1.0 | 1 | 6 | LOW      | current UTC time |
  | -1.0 | 2 | 5 | LOLO     | current UTC time |
  |  0.1 | 2 | 5 | LOLO     | held by HYST 0.2 |
  |  0.3 | 1 | 6 | LOW      | released above 0.2 |
  |  5.0 | 0 | 0 | NO_ALARM | current UTC time |
  |  9.0 | 1 | 4 | HIGH     | current UTC time |
  | 11.0 | 2 | 3 | HIHI     | current UTC time |

Not yet done: the same check with real `pvxput`/`pvxget`, and any FreeRTOS
target build. Both should be run on the target setup and the output kept.

## Fixes made in this review

1. **Makefile default goal.** `config/components.mk` is included before
   `all:`, so its config-header rule was the default goal. A plain
   `make OS=LINUX` only generated `paras_config.h`, built nothing, reported
   success, and left any older executables in place. This is the most
   likely reason an IOC could still report LOW for -1.0 after a "rebuild".
   `.DEFAULT_GOAL := all` is now set before the include.
2. **Compiler warning.** `formatUtc()` in `Shell/IOCCommands.cpp` (the
   `timeShow` / `timeSet` output) could truncate for extreme timestamps
   (`-Wformat-truncation`). The buffer is now sized for the worst case.
   This warning had been hidden by fix 1.
3. **Documentation.** This note and the "no warnings" lines in
   `VALUE_ALARM_FIX.md` and `../TIMESTAMP.md` were corrected; those earlier
   build checks had run against the same do-nothing default goal.

## Review findings with no change needed

- Every network write path (PUT, PUT_GET, ARRAY) goes through
  `PARASIOC::put()`, so it reaches record support, the shared value-alarm
  evaluator and timestamping. All other record accesses in
  `PVAConnection.cpp` are read-only.
- Both `PVAServerDemo` and `PARASIOCTest` pass `PARASIOC` to `PVAUDP`.
  No server binary uses a service that bypasses record processing.

## If pvxget still reports LOW for -1

1. Run `make OS=LINUX` (or `make OS=LINUX all`) and confirm it compiles
   sources, not just `GEN paras_config.h`.
2. Stop all old IOC processes and start the executable from this tree.
3. If the result is still LOW, capture the IOC startup path and the build
   log.
