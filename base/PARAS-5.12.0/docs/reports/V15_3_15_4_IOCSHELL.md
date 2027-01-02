<p align="center"><img src="../images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS V15.3/V15.4 IOC shell increment

This increment builds on the V15.2 Linux IOC shell baseline.

## Commands

- `help [command]` — list commands or show command usage.
- `version` — report the PARAS shell version.
- `pvlist` / `pvinfo <pv>` — existing PARAS PV commands.
- `dbl` — list registered database record names.
- `dbpr [pv]` — print flattened field/value pairs for one record, or all records.
- `dbgf <pv.field>` — read a field from a consistent record snapshot. Nested fields use dot notation, e.g. `dbgf TEST:AI.value` or `dbgf TEST:READING.sensor.count`.
- `dbgrep <substring>` — list record names containing a case-sensitive substring.
- `exit` — request orderly IOC shutdown.

These are PARAS implementations using the PARAS IOC and PV snapshot APIs. They do not depend on EPICS Base database internals. `dbpr` currently prints values; it does not implement every EPICS `dbpr` formatting option.

## Shutdown behavior

The Linux `exit` handler requests shutdown from the main application thread. The application stops the scanner, stops the PVA UDP/TCP listener workers, closes transport sockets, joins the shell thread, and exits. Linux UDP receive and TCP accept waits are bounded so the listener workers can observe the stop request.

This shutdown path has been exercised in a local Linux run with `exit`. Active per-client PVA connection workers are still detached by the existing transport architecture; graceful draining of those client workers is not yet implemented and should be treated as follow-up work for shutdown with active clients.

The FreeRTOS UART console is not part of this increment. The portable command registry and shell remain platform-independent, but only the Linux console frontend is currently wired into the demo application.

## Output synchronization

Linux console writes and PVA logger output share `g_logMutex`. The AI record/device diagnostic printf paths now use that same mutex so their individual diagnostic lines do not corrupt shell output. Other direct `printf` sites elsewhere in the project may still need migration to the common logging API.

## Validation performed

- Linux `make OS=LINUX all`: passed.
- Linux `make OS=LINUX test`: passed (HostileInputTest, PVValueMergeTest, FrameTest, ScannerServiceTest, IOCShellTest, OSALTimerEventTest).
- Linux scripted shell smoke test for `help`, `dbl`, `dbpr TEST:AI`, `dbgf TEST:AI.value`, `dbgrep TEST`, and `exit`: passed; process exited with status 0.
- FreeRTOS build was attempted in the current environment but could not complete because the configured external FreeRTOS include tree was not present (`FreeRTOS.h: No such file or directory`). This is an environment limitation, not a passing FreeRTOS build result.
