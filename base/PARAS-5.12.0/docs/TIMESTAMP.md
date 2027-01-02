<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# Record timestamps

## Before
No record was ever timestamped. Every PV except the NDArray simulator
published timeStamp.secondsPastEpoch = 0 (1970-01-01). The simulator used
std::chrono::system_clock, which has no meaningful wall clock on FreeRTOS.

## Time source: OSAL/OSALTime.h
- `getCurrentTime(TimeStamp&)`: POSIX-epoch seconds + nanoseconds; false
  when no valid time exists.
- `setTimeProvider(fn, ctx)`: custom source (timing system, GPS/PTP, FPGA
  timestamp counter). Overrides the OS default on any target. Must be
  fast, non-blocking and thread-safe.
- Linux (`OSALTimeLinux.cpp`): clock_gettime(CLOCK_REALTIME).
  `setCurrentTime()` returns false; the OS owns the clock.
- FreeRTOS (`OSALTimeFreeRTOS.cpp`): `setCurrentTime()` calibrates a
  tick-based clock (from SNTP, an RTC or the shell). Resolution is one
  tick. Uses vTaskSetTimeOutState() for a 64-bit tick count, so tick
  wrap-around is handled even if the clock is not read for weeks.
  Before calibration there is no valid time.

## Record stamping: IOC/RecordTimeStamp.h
The IOC stamps a record after successful processing (scan, I/O Intr,
event, forward link, dbtr) and after a successful PUT, inside the record
lock, so GET and MONITOR see a timestamp that belongs to the value.
- A failed PUT rolls the timestamp back together with the value.
- A timestamp sent by the client in a PUT is replaced (TSE 0).
- With no valid time, the previous timestamp is kept and processing
  still succeeds.
- Records without timeStamp fields are left alone; no fields are created.

TSE field:
- `0`: IOC time (default).
- `-2`: device support sets timeStamp; the IOC leaves it alone.
- Anything else is rejected at load (event-system times are not
  implemented).
- Without TSE, the default comes from `DeviceSupport::providesTimeStamp()`
  (new virtual, default false). DevNDArraySim returns true, and now takes
  its frame time from the OSAL clock.

## Structure records
`structure` and `structureArray` records get top-level `alarm` (alarm_t:
severity, status, message) and `timeStamp` (time_t: secondsPastEpoch,
nanoseconds, userTag), like the normative types. A field the database
already defines under either name is kept as defined and not added again.

## UDF alarm
Every record starts with message "UDF" (status 2) and the severity of its
`UDFS` field, INVALID by default, as EPICS dbCommon (5.11.0; before, severity
0): CA clients see `UDF INVALID` until the record is processed. A successful
processing (scan, event, I/O Intr, FLNK, PINI, PUT) clears it to NO_ALARM.
Only that exact UDF state is cleared; value alarms and alarms set by device
support are left as they are. A device support that reads the device's
value at initialization starts the record defined (NO_ALARM): DTYP
"Driver", StreamDevice `@init`, the Modbus output readback, as asyn and
StreamDevice do in EPICS.

## Records that never process: PINI
A Passive record (no SCAN) is processed only by a PUT, dbtr, a forward link
or an event. Until then it keeps timeStamp 0 and the load-time UDF INVALID alarm,
even though VAL/INP gave it a value. EPICS behaves the same way. A client
that refuses INVALID inputs (a sequencer, a CA client with MS links) waits
for such a record: give setpoints `PINI YES`.

`field(PINI, "YES")` processes the record once when the IOC starts:
`PARASIOC::startScanner()` runs PINI first, then starts scanning
(`processAtInit()` can also be called directly; PARASIOCTest does). Not at
database load: on FreeRTOS the database is loaded in main(), before the
scheduler, network and clock exist. Device support, value alarms, timestamp
and forward link all run, as at EPICS iocInit; each record at most once.
Accepted: YES / NO / 1 / 0 (default NO). RUN, RUNNING, PAUSE and PAUSED are
rejected at load (not implemented). A record that fails to process at init is
reported; the IOC still starts.

A PINI record only gets a timestamp if the clock is valid when the IOC
starts. If the clock is set later (timeSet), it keeps 0 until it next
processes.

tests/db/paras_all_records.db: TEST:AI now has PINI YES, so it starts with a
timestamp and alarm HIHI (12.5 > HIHI 10).

## IOC shell
- `timeShow`: current clock in UTC.
- `timeSet <secondsPastEpoch> [nanoseconds]`: set the FreeRTOS clock.
  Refused on Linux.

## SNTP client: EPICS_TS_NTP_INET

For targets where the IOC owns its clock (FreeRTOS boards and QEMU, uC/OS-III),
PARAS has an SNTP client (`Framework/ParasTimeSync.cpp`, RFC 4330 / RFC 5905
client mode). Point it at an NTP server such as chrony:

| Variable | Meaning | Default |
| --- | --- | --- |
| `EPICS_TS_NTP_INET` | NTP server, `address[:port]`, numeric IPv4 | unset: no SNTP |
| `PARAS_NTP_WAIT` | seconds `iocInit` waits for the first answer | 10 |
| `PARAS_NTP_PERIOD` | seconds between later updates; 0: only at start | 64 |

On a board image, put them in the IOC's `env` file
(`iocBoot/<ioc>/env`, `EPICS_TS_NTP_INET=192.168.1.11`).

- **When.** `iocInit` asks the server first, before the records, the PVA and
  CA servers and TLS start, so Secure PVA can check certificate dates (it does
  that once, when it starts). It retries once a second until
  `PARAS_NTP_WAIT` runs out, so a link still negotiating does not matter.
- **Then.** An `NTPSync` task (priority `kPriorityNetworkLow`) asks again every
  `PARAS_NTP_PERIOD` s and sets the clock to the answer, so the tick clock does
  not drift; after a failure it retries every 10 s and logs the failure and the
  recovery once each.
- **Accepted replies.** From the server's address and port, a server reply
  (mode 4) that echoes the request's nonce, from a synchronised server (leap
  indicator not 3, stratum 1..15). Stratum 0 (kiss-o'-death: `RATE`, `DENY`)
  is reported and leaves the clock alone. The time is the server's transmit
  time plus half the network delay; the local clock plays no part, so this
  works when it is unset.
- **No answer.** `iocInit` continues with the clock as it was (unset, or from
  the RTC) and logs `NTP: no time from ...`; the update task keeps trying, but
  TLS stays off for this boot if it had no valid clock when it started.
- **Linux, RTEMS.** The operating system owns the clock (chronyd, ntpd): the
  client only queries and never sets it.

Shell: `ntpShow` (server, answers and failures, last offset and delay, last
set) and `ntpSync [address[:port]]` (ask now, set the clock, print the
offset; on Linux a quick way to test a server).

The server must answer clients. chrony does not by default: add
`allow 192.168.1.0/24` (your IOC network) to `/etc/chrony/chrony.conf`, open
UDP 123, and restart chronyd; `chronyc clients` then lists the IOC. On a
network without an upstream time source add `local stratum 10`, or chrony
answers as unsynchronised and PARAS refuses the time.

## FreeRTOS: setting the clock
- FreeRTOS POSIX port (`make OS=FREERTOS`): the clock calibrates itself from
  the host clock on first use; nothing to do.
- Board: the demo's application task calls `paras_time_init()` after the
  network is up and before the IOC starts. It is a weak, empty default;
  implement it to set the clock from SNTP, an RTC or a timing system
  (`setCurrentTime()`, or `setTimeProvider()` for a hardware counter). If the
  clock is still unset, the demo prints a warning and records keep
  timestamp 0.

## Vitis / FreeRTOS
Add `OSAL/FreeRTOS/OSALTimeFreeRTOS.cpp` to the project. The new headers need no
project changes. Set the clock at startup (SNTP/RTC callback, or
`setTimeProvider`) before records are processed; until then, records keep
timestamp 0.

## Validation
- `tests/TimeStampTest.cpp` (`make test-timestamp`), Linux.
- OSALTimeFreeRTOS.cpp compiled against a stub kernel with a 16-bit tick
  type: carry into seconds, 100 tick wraps without reads, provider
  override. Not built with the real FreeRTOS toolchain.
- PVAServerDemo with tests/db/paras_all_records.db: TEST:AI is 0 before
  processing and the current time after `dbtr`; CAM1:TEST:SIM keeps the
  device time (timeStamp equals dataTimeStamp).
- Build: see reports/ALARM_TIMESTAMP_FINAL_VALIDATION.md for the current, verified
  build and test results.

## Not done
- No TIME alarm is raised when no valid time is available.
