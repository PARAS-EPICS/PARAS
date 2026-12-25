<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# StreamDevice protocols (`DTYP "stream"`)

PARAS reads EPICS StreamDevice protocol files (`.proto`) and uses them to
talk to message-based devices such as magnet power supplies, gauges and
controllers, over TCP: the device's own Ethernet port, or a terminal server
(Moxa NPort and the like) for a device with a serial port. The records are
ordinary EPICS records, served over CA and PVA like any other record.

The stream support is built only on the OSAL (sockets, mutexes, tasks,
clock), like the rest of PARAS, so it runs on every OS PARAS runs on:
Linux, FreeRTOS, uC/OS-III and RTEMS.

Most existing `.proto` files work unchanged. The supported subset is listed
under [Not supported](#not-supported).

## Quick start: Danfysik System 8000

`Demo/StreamExample` contains `danfysik.proto` and `db/danfysik.db`, which give
a Danfysik 8000 its current, voltage, setpoint, power, polarity, interlock,
ramping, status and version. `paras-danfysik-sim` simulates the supply.

```sh
make OS=LINUX                           # builds the IOC and paras-danfysik-sim
./build/LINUX/paras-danfysik-sim --port 4001 &

export PARAS_STREAM_PORT_PS1=127.0.0.1:4001
export STREAM_PROTOCOL_PATH=Demo/StreamExample
./build/LINUX/CAPVAServerDemo Demo/StreamExample/db/danfysik.db build/LINUX/parasSupport.dbd
```

In another terminal:

```sh
./build/LINUX/paras-caput PS1:CURRENT:SP 50       # or paras-pvput
./build/LINUX/paras-caput PS1:POWER On
./build/LINUX/paras-camonitor PS1:CURRENT PS1:RAMPING   # or paras-pvmonitor
```

The current ramps to 50 A, and `PS1:RAMPING` changes to `Ramping` and then
back to `Stable`. In the IOC shell, `dbior stream` lists the ports with their
counts of writes, reads, timeouts and mismatches.

For a real supply, point `PARAS_STREAM_PORT_PS1` at its terminal-server port
(for a Danfysik with RS-232, a terminal server set to 9600 8N1, raw TCP). The example scales 100 A full scale (`ESLO 0.0001`), so
change ESLO for another model.

## Records

| Record | Formats | Notes |
|---|---|---|
| ai, ao | `%d %i %u %x %o %b` → RVAL (LINR, ESLO, EOFF apply); `%f %e %g` → VAL | |
| longin, longout | integer formats → VAL | |
| bi, bo | `%{a\|b}` → state index; integer → RVAL | |
| mbbi, mbbo | `%{a\|b\|…}` → state index; integer → RVAL (state values) | |
| stringin, stringout | `%s %c %[…]` | |

Link: `@<file> <protocol>[(arg1,arg2,…)] <port>`

```
record(bi, "PS1:INTERLOCK") {
    field(DTYP, "stream")
    field(INP,  "@danfysik.proto getStatusBit(3) PS1")
    field(SCAN, "1 second")
}
```

The file is used as given, or searched for in `STREAM_PROTOCOL_PATH`, which is
a colon-separated list (default `.`).

### Ports

The port is either a name or an address:

| Form | Meaning |
|---|---|
| `PS1` | a name; its address comes from the environment variable `PARAS_STREAM_PORT_PS1` |
| `host:port`, `tcp://host:port` | TCP |

All records on one port share one connection. A protocol runs from start to
end under the port's lock, so one record's `out` and `in` are never
interleaved with another record's messages.

## Behaviour

**Processing.** A record runs its protocol when it processes, and the run is
bounded by `ReplyTimeout` and `ReadTimeout`. A port that is down fails at
once. It reconnects in the background, first after 1 s and then backing off
to 5 s.

**Scans do not wait for the device.** When a record is processed by a scan,
an event, I/O Intr or a link, its protocol runs on its port's own worker
task, and the record completes when the reply is in: then it gets its value,
alarm and time stamp, posts one monitor update, and follows its output and
forward links (as EPICS asynchronous device support with PACT). Meanwhile
the IOC's scan task carries on with every other record, so a silent or slow
device delays only the records on its own port. A scan that comes while the
record is still waiting is skipped.

**Puts wait for the device.** A put (CA or PVA) to a stream output runs its
protocol at once and returns when the device has answered, so the client
gets the real result: an error if the device does not respond. A put made
while a scan of the same record is still running wins: the scan's late
result is dropped.

**Outputs.** Outputs run `@init` at start, so the record starts from the
device's value (bumpless).

**I/O Intr.** A record with `SCAN "I/O Intr"` whose protocol starts with `in`
processes once for each unsolicited message that matches it. Messages that do
not match are ignored.

**Alarms.**

| Condition | Alarm |
|---|---|
| No connection, or the port is busy | INVALID / COMM |
| No reply within ReplyTimeout | INVALID / TIMEOUT |
| Input does not match the protocol | INVALID / CALC |
| Write failed | INVALID / WRITE |
| Value out of the record's range | MAJOR / HWLIMIT |
| Before the first success | INVALID / UDF |

Over PVA, the alarm message carries the detail, for example which part of the
reply did not match.

**Handlers.** `@init`, `@mismatch`, `@replytimeout`, `@readtimeout` and
`@writetimeout` are supported.

## Language supported

- **Settings:** `Terminator`, `InTerminator`, `OutTerminator`, `ReplyTimeout`,
  `ReadTimeout`, `WriteTimeout`, `LockTimeout`, `PollPeriod`, `MaxInput`,
  `ExtraInput`.
- **Variables:** variables and `$1`…`$9` arguments.
- **Commands:** `out`, `in`, `wait`, `event`, `connect`, `disconnect`.
- **Formats:** `%d %i %u %x %o %b %f %e %g %c %s %r %{…} %[…]` and
  `%<checksum>` (sum, sum8, sum16, sum32, xor, crc8, crc16, ccitt16, lrc, hexlrc), with the
  flags `* ? - + 0 #`, width and precision.
- **Escapes:** escapes and named characters (`CR`, `LF`, `STX`, `ETX`,
  `0x..`, …).

## Not supported

PARAS refuses the following with a clear error when it loads the record,
rather than reading them wrongly:

- Field redirection `%(PV.FIELD)`
- Regular expressions `%/…/`
- `exec`
- `%D`, `%R`, `%T`, `%m`
- A bus address after the port (asyn multi-device ports): one device per port
- Serial addresses (`serial:/dev/...`): use a terminal server

Waveform/array records have no stream support. `Separator` (used only for
arrays) is accepted and has no effect.

Protocol files are read with the C++ library (`std::ifstream`), as `.db`
files are, so the target needs a file system for them.

## Tests

| Target | What it runs |
|---|---|
| `make OS=LINUX test-stream-protocol` | parsing, every format and flag, checksums and matching |
| `make OS=LINUX test-stream` | the example and the other record types against `paras-danfysik-sim`, over PVA or CA, including I/O Intr, timeouts, mismatches, interlocks and reconnects |

The simulator takes test controls on standard input: `mute`, `garbage`,
`delay`, `drop`, `interlock`, `unsolicited` and `stats`. The comment at the
top of `tools/stream/paras_danfysik_sim.cpp` describes them.
