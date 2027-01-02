<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# Modbus TCP

PARAS talks to any Modbus TCP device — PLCs, power supplies, vacuum
controllers, meters, Modbus RTU-to-TCP gateways — through the device support
`DTYP "Modbus TCP"`. The records are ordinary EPICS records, served over CA and
PVA like any other.

`paras-modbus-server` is a Modbus TCP server (device simulator) for tests and
bench work without the real device.

## Records and links

| Record | Reads / writes | Tables | Notes |
|---|---|---|---|
| ai | value | HR, IR | integer types give RVAL (LINR, ESLO, EOFF, ASLO apply); FLOAT32/FLOAT64 give VAL directly |
| ao | value | HR | integer types write RVAL; float types write VAL |
| longin | value | HR, IR | also `bit=` (0/1) |
| longout | value | HR | |
| bi | state | COIL, DI, or a register `bit=` | non-zero register = 1 without `bit=` |
| bo | state | COIL, or a register `bit=` | a register bit is written with read-modify-write |
| mbbi / mbbiDirect | RVAL | HR, IR | states from ZRVL..FFVL, SHFT, MASK as usual |
| mbbo / mbboDirect | RVAL | HR | writes the state value (ZRVL..FFVL) |

The link (INP for inputs, OUT for outputs):

```
@host[:port] [unit=N] table=HR|IR|COIL|DI addr=N [type=T] [order=O] [bit=N] [poll=ms] [timeout=ms]
```

| Key | Default | Meaning |
|---|---|---|
| host:port | port 502 | IPv4 address or host name of the device or gateway |
| unit | 1 | unit identifier 0..255 (many TCP devices want 1 or 255; gateways use it to select the RTU slave) |
| table | (required) | HR holding registers, IR input registers, COIL coils, DI discrete inputs |
| addr | (required) | **protocol address, starting at 0**. Register "40001" in a manual's 1-based list is `table=HR addr=0`; "30101" is `table=IR addr=100`. Decimal or 0x hex. |
| type | UINT16 (registers), BIT (coils/DI) | UINT16, INT16, UINT32, INT32, FLOAT32, FLOAT64, BCD16 |
| order | ABCD | for 32/64-bit types: ABCD (high word first, the Modbus convention), CDAB (word swap, common in PLCs and meters), BADC (byte swap), DCBA (little-endian) |
| bit | — | 0..15: one bit of a 16-bit register (bi, bo, longin) |
| poll | 100 | input polling period in ms (10..3600000) |
| timeout | 1000 | response timeout in ms (whole seconds on the OSAL receive timeout) |

Examples:

```
record(ai, "PS1:I:RB") {
    field(DTYP, "Modbus TCP")
    field(INP,  "@192.168.10.21 unit=1 table=IR addr=0 type=FLOAT32 order=CDAB poll=200")
    field(SCAN, "I/O Intr")
    field(EGU,  "A")
    field(HIGH, "95") field(HSV, "MINOR")
}
record(ao, "PS1:I:SP") {
    field(DTYP, "Modbus TCP")
    field(OUT,  "@192.168.10.21 unit=1 table=HR addr=10 type=FLOAT32 order=CDAB")
    field(DRVL, "0") field(DRVH, "100")
}
record(ai, "VAC1:P") {                       # 16-bit raw ADC, 0..10 V = 0..32000
    field(DTYP, "Modbus TCP")
    field(INP,  "@vac-plc table=IR addr=3 type=INT16")
    field(SCAN, "I/O Intr")
    field(LINR, "LINEAR") field(ESLO, "0.0003125") field(EGU, "V")
}
record(bo, "PS1:ON") {
    field(DTYP, "Modbus TCP")
    field(OUT,  "@192.168.10.21 table=COIL addr=0")
    field(ZNAM, "Off") field(ONAM, "On")
}
record(bi, "PS1:INTLK") {
    field(DTYP, "Modbus TCP")
    field(INP,  "@192.168.10.21 table=HR addr=40 bit=3")
    field(SCAN, "I/O Intr")
    field(ZNAM, "OK") field(ONAM, "Tripped") field(OSV, "MAJOR")
}
record(mbbo, "PS1:MODE") {
    field(DTYP, "Modbus TCP")
    field(OUT,  "@192.168.10.21 table=HR addr=41")
    field(ZRVL, "0") field(ZRST, "Off") field(ONVL, "1") field(ONST, "Local") field(TWVL, "2") field(TWST, "Remote")
}
```

## How it works

```
records ──read()──> latest data of their poll block     (never waits on the network)
        <─I/O Intr── scanIoRequest on change or on a change of state

one task per host:port ── connects, polls each block when due, sends writes first
                          reconnects with back-off 0.5 s .. 10 s
```

- **One connection per host:port**, shared by every record that names it; the
  device sees one client however many records there are. Records with the
  same unit, table, address, length and poll period share one poll block (one
  request).
- **Inputs** never block: any SCAN works. `SCAN "I/O Intr"` processes the
  record when the data change, and when the state changes (device lost or
  back), so alarms appear without a periodic scan.
- **Outputs** write when they process (put, PINI, FLNK, SCAN) and wait for the
  device's answer (bounded by the timeout), so the alarm describes that write.
  A write while the device is disconnected is **refused, not queued**: a stale
  setpoint must not reach a device when it comes back.
- **Initial readback**: at start, each output reads its register once and
  starts from the device's value (ao, longout, bo, mbbo state, mbboDirect), so
  a restart of the IOC does not push old values into the device (bumpless
  start). With the device down at start, the record keeps its VAL and logs a
  warning.
- A timeout or a malformed response closes the connection (the stream
  position is unknown); Modbus exception responses keep it.

## Alarms

| Condition | Severity / status | alarm.message (PVA) |
|---|---|---|
| no connection, connection lost, no response | INVALID / COMM | `COMM: cannot connect to host:port`, `COMM: no response within 1000 ms` |
| Modbus exception on a read | INVALID / READ | `READ: exception 2 (illegal data address)` |
| Modbus exception on a write | INVALID / WRITE | `WRITE: exception 3 (illegal data value)` |
| value does not fit the type (e.g. 70000 into UINT16) | INVALID / HWLIMIT | nothing is written |
| a read value does not fit the record (e.g. UINT32 3000000000 into a longin) | MAJOR / HWLIMIT | `HWLIMIT: value 3000000000 does not fit a longin`; the value is clamped |
| no data yet after start | INVALID / UDF | |

While a device is away, inputs keep their last value with INVALID severity.
When it is back, the next successful read clears the alarm, with no restart
needed. Value alarms (HIGH, HIHI, …) apply to Modbus inputs as to any record.
Over CA the status is the condition (COMM, READ, …); over PVA the message
carries the detail.

## Shell

```
paras> dbior "Modbus TCP"
Driver: Modbus TCP
  192.168.10.21:502  connected  blocks 12  requests 48211  responses 48211  exceptions 0  timeouts 0  writes 37  connects 1
  vac-plc:502  NOT connected  blocks 3  ...  (cannot connect to vac-plc:502)
```

`dbior` with no argument lists every driver report.

## paras-modbus-server

```
paras-modbus-server --port 5020 --set IR:0=3.25:FLOAT32:CDAB --set HR:40=8 --ramp IR:10:200
```

| Option | Meaning |
|---|---|
| `--port N` | TCP port (default 5020; 502 needs root or CAP_NET_BIND_SERVICE) |
| `--bind ADDR` | listen address (default 0.0.0.0) |
| `--size N` | entries per table (default 10000); reads beyond answer exception 2 |
| `--unit N` | answer only unit N (others: exception 11) |
| `--set TABLE:ADDR=VALUE[:TYPE[:ORDER]]` | initial value |
| `--ramp TABLE:ADDR[:MS]` | add 1 (or toggle a bit) every MS ms, for I/O Intr tests |

Commands on standard input: `set TABLE ADDR VALUE [TYPE [ORDER]]`,
`get TABLE ADDR [TYPE [ORDER]]`, `mute on|off` (stop answering: clients time
out), `drop` (close all client connections), `stats`, `quit`. It serves
function codes 1, 2, 3, 4, 5, 6, 15 and 16 to any number of clients.

## Build and test

The options `PARAS_DEVICE_<RECORD>_MODBUS` (AI, AO, BI, BO, LONGIN, LONGOUT,
MBBI, MBBO, MBBI_DIRECT, MBBO_DIRECT) are on by default for Linux and RTEMS,
which share the POSIX socket layer. They need `PARAS_SCANNER`.

```
make OS=LINUX all                      # IOC with Modbus, and build/LINUX/paras-modbus-server
make OS=LINUX test-modbus-protocol     # frames vs the specification, types, orders, links, server
make OS=LINUX test-modbus              # device support vs paras-modbus-server (35 checks)
```

## Limits of this version

- **FreeRTOS (BZ10V2)**: the OSAL TCP `connect()` exists
  (`OSAL/FreeRTOS/OSALSocketFreeRTOS.cpp`, `FreeRTOS_connect`, used by the
  LLRF network driver), but Modbus has not been run on a board yet, so the
  options stay off in a FreeRTOS image unless you ask for them:
  `make OS=FREERTOS BOARD=BZ10V2 PARAS_TCP_CLIENT_RTOS=y` (experimental; it
  also keeps StreamDevice). Report the result so the default can change.
- **uC/OS-III**: the simulator's socket layer has no `connect()`; Modbus is
  off there.
- RTEMS builds the code with the POSIX socket layer, but it was not run on
  RTEMS for this version.
- Not yet supported: Modbus RTU over a serial line (use a TCP gateway),
  waveform records (block reads into arrays; the waveform record support
  does not read devices yet), function codes 22/23, strings in registers.
- Timeouts have whole-second resolution on the receive side.
