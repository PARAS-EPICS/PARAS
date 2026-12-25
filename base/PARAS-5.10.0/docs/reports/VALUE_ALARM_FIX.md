<p align="center"><img src="../images/paras-logo.png" alt="PARAS" width="120"></p>

# Value-alarm evaluation fix

## Defect
`paras::evaluateValueAlarm()` (RecordSupport/ValueAlarmSupport.h) checked
"is the previously active alarm still held by hysteresis?" for all four
levels before any fresh limit test. An active, less severe alarm therefore
shadowed a more severe one. Reproduced on TEST:AI (tests/paras_all_records.db):
PUT 1.0 (LOW), then PUT -1.0 gave severity=1, status=6, "LOW" instead of
LOLO. HIGH -> value above HIHI stayed HIGH the same way.

## Fix (shared routine, not AiRecordSupport)
- Levels are tested once each in priority order: HIHI, LOLO, HIGH, LOW,
  then NO_ALARM. First match wins.
- Hysteresis is folded into each level's own test and widens only the
  level that was already active:
  HIHI holds while value >= HIHI - HYST; LOLO holds while value <= LOLO + HYST
  (clears once the value rises above LOLO + HYST); same for HIGH / LOW.
- A level is disabled when its limit is unset (NaN) or its severity is
  NO_ALARM, as in EPICS. Previously such a level could still fire with
  severity 0 and a HIHI/LOLO status.
- Split into `selectValueAlarm(value, limits, previous)` (pure, no PVRecord)
  and the `evaluateValueAlarm(record)` adapter. The adapter now accepts
  Float64, Int32 and Int64 values, so longin and other numeric records can
  call it unchanged.

## Related fix
`getSeverityField()` (PVA/PVRecordFactory.cpp) used `std::stoi` for
anything other than MINOR/MAJOR/INVALID, so `field(HHSV, "NO_ALARM")`
threw an uncaught exception and aborted the IOC on load. It now accepts
NO_ALARM and 0..3, and reports (and disables) unknown values.

## Validation
- `tests/ValueAlarmTest.cpp` (`make test-value-alarm`): 32 checks covering
  priority, escalation over active alarms, both hysteresis boundaries,
  no hysteresis on entry, disabled levels, inactive valueAlarm, non-finite
  values, plus the IOC PUT path on TEST:AI from paras_all_records.db.
- Required check: PUT -1.0 -> severity=2, status=5, message="LOLO"
  (both from NO_ALARM and with LOW active).
- Build: see ALARM_TIMESTAMP_FINAL_VALIDATION.md for the current, verified
  build and test results.
- Linux host only. Not validated on FreeRTOS/BZ10V2 or with a real
  pvput client.
