<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# Channel Access server

PARAS can serve its records over Channel Access (CA protocol 4.13, as EPICS
Base RSRV does), so EPICS 7 CA clients (`caget`, `caput`, `camonitor`,
`cainfo`, pyepics, Phoebus, QEFramework) use a PARAS IOC like any EPICS IOC.

## Build and run

```sh
make OS=LINUX PARAS_CONFIG=config/ca.config            # builds build/LINUX/CAServerDemo
./build/LINUX/CAServerDemo my.db                         # DBD defaults to the generated one
caget -d DBR_CTRL_DOUBLE MY:AI
```

`config/ca.config` selects `PARAS_PROTO_CA=y` and `PARAS_PROTO_PVA=n`. Until
the PVA server takes its monitor updates through `MonitorFanout`, an image
carries one protocol (see `docs/BUILD_CONFIGURATION.md`). The CA image links
the record data model from `PVA/` but no pvAccess transport code.

`CAServerDemo` starts on Linux, FreeRTOS, uC/OS-III and RTEMS, following
`PVAServerDemo`. Testing on the RTOS targets, the Vitis set-up for the BZ10V2
and the build-time settings (ports, beacon address, circuit count, task
stacks) are in `docs/CA_RTOS_TEST.md`.

Environment (Linux; build-time macros on the RTOS targets), with the EPICS
meaning:

| Variable | Default | Use |
| --- | --- | --- |
| `EPICS_CA_SERVER_PORT` | 5064 | UDP search and TCP port |
| `EPICS_CA_REPEATER_PORT` | 5065 | Beacon destination port |
| `EPICS_CAS_BEACON_ADDR_LIST` | 255.255.255.255 | Beacon destinations, space separated |
| `EPICS_CA_MAX_ARRAY_BYTES` | 262144 | Largest payload sent or accepted |

## CA and PVA in one image

`make OS=LINUX PARAS_CONFIG=config/ca_pva.config` builds `CAPVAServerDemo`
(Linux, FreeRTOS, uC/OS-III and RTEMS start-up): `PVAServerDemo` with the CA
server attached to the same database, IOC and monitor fan-out.

```sh
./build/LINUX/CAPVAServerDemo tests/db/ca_e2e.db
caget XP:AO ; pvget XP:AO             # the same record, both protocols
```

Both servers get the IOC's monitor events (MDEL/ADEL, alarm changes) from
`MonitorFanout`; each processing, including a put from either protocol,
reaches each client once. NTNDArray records, `waveform` with FTVL STRING
and group PVs (`docs/GROUP_PV.md`) are served by PVA only. A `structure`
record whose `value` member is a double, int32, string, double array or enum also
answers CA, with that `value` as VAL (its other members are PVA only). See
`docs/MONITOR_EVENTS.md`, which also describes what changed for PVA clients.

Ports: PVA TCP 5075 / UDP 5076 (`EPICS_PVA_SERVER_PORT`,
`EPICS_PVA_BROADCAST_PORT` on Linux; `PARAS_PVA_TCP_PORT`,
`PARAS_PVA_UDP_PORT` at build time), CA 5064 / 5065 as above.

## Diagnostics

With the IOC shell:

| Command | Shows |
| --- | --- |
| `casr [level]` | server state, and per client `user@host`, CA version, channel and subscription counts; level 1 lists each client's channels |
| `catrace 1` / `catrace 0` | logs each search, TCP connection, version/host/user message and channel creation with a millisecond time stamp, to see where a slow connect spends its time |

## What clients see

A record `X` is the channel `X` (same as `X.VAL`). Its native type follows
the record:

| Records | Native type | Count |
| --- | --- | --- |
| ai, ao | DBF_DOUBLE | 1 |
| longin, longout | DBF_LONG | 1 |
| bi, bo | DBF_ENUM (ZNAM/ONAM as state strings) | 1 |
| stringin, stringout | DBF_STRING (40 characters with the NUL) | 1 |
| mbbi, mbbo | DBF_ENUM (ZRST..FFST as state strings) | 1 |
| mbbiDirect, mbboDirect | DBF_LONG | 1 |
| waveform (FTVL DOUBLE) | DBF_DOUBLE | NELM (dynamic size: NORD) |

A waveform with FTVL STRING (PARAS 5.4.0) is served over pvAccess only; a CA
search for it gets no answer yet.

Every readable DBR type is served (0-34, DBR_STSACK_STRING, DBR_CLASS_NAME).
The STS/TIME/GR/CTRL metadata comes from the
record's structure: alarm severity and status (STAT from the alarm message,
e.g. `UDF`, `HIHI`), time stamp (converted to the EPICS epoch; a record never
processed reads as 0, as in EPICS), units, precision, display limits
(LOPR/HOPR), control limits (DRVL/DRVH for ao/longout, LOPR/HOPR for
ai/longin), and alarm limits (reported as NaN when their severity is
NO_ALARM, as EPICS 7 does; integer DBR types carry 0 instead).

For the records in `tests/db/limits_test.db`, `caget -d DBR_CTRL_DOUBLE` and
`DBR_CTRL_LONG` give the same values from PARAS as from EPICS 7 softIoc;
`tests/ca_e2e_test.py` checks this.

## PVA-only records in a CA-only image

Records whose type needs the pvData record support (`ndarray`/NTNDArray,
`structure`, `structureArray`) and group PVs (`info(Q:group)`) are built only
into an image with PVA. (In a CA+PVA image a `structure` record with a
scalar `value` member is also readable over CA, as above.)
A CA-only IOC loading a database that contains them skips those records with
a warning and loads everything else, so one database serves CA-only,
PVA-only and CA+PVA images:

```text
Record PT:CAM:SIM:U16: type 'ndarray' is served by PVA only and is not built in this image (CA-only, or PARAS_RECORD_* off): skipped
7 PVA-only record(s) skipped; 49 record(s) to load
```

A link from another record to a skipped record fails as any link to a
missing record does.

## Several IOCs on one machine

As with EPICS, any number of PARAS IOCs can run on one machine with the
same port settings. The UDP search ports (CA 5064, PVA 5076) are shared.
When the TCP port (CA 5064, PVA 5075) is already taken, the IOC serves on a
free port chosen by the operating system and announces it in its search
replies and beacons, so clients find it without configuration:

```text
CA: TCP port 5064 is in use (another IOC?); serving on port 38841
PVA TCP port 5075 is in use (another IOC?); serving on port 33109
```

Searches must reach every IOC: the default (broadcast) address list does.
With a unicast list such as `EPICS_CA_ADDR_LIST=127.0.0.1`, only the IOC
started last receives the search, as with EPICS rsrv; use the broadcast
address (`EPICS_CA_ADDR_LIST=127.255.255.255` on one machine, or the
subnet's), or give each IOC its own ports (`EPICS_CA_SERVER_PORT`,
`EPICS_PVA_SERVER_PORT`, `EPICS_PVA_BROADCAST_PORT`).
`make test-port-fallback` checks this. The fallback needs an OS layer that
reports the chosen port (Linux and RTEMS); on FreeRTOS and uC/OS an IOC still
needs its configured port.

Field channels (`X.FIELD`), read-only except where marked writable:

| Fields | Records |
| --- | --- |
| DESC, NAME, RTYP, DTYP, SEVR, STAT | all served records (stringin/stringout included) |
| EGU, HOPR, LOPR | ai, ao, longin, longout, waveform |
| PREC | ai, ao, waveform |
| DRVH, DRVL | ao, longout |
| HIHI, HIGH, LOW, LOLO, HHSV, HSV, LSV, LLSV, HYST | ai, ao, longin, longout |
| ZNAM, ONAM | bi, bo |
| NELM, NORD | waveform |
| RVAL, ROFF, ESLO, EOFF, ASLO, AOFF, LINR | ai, ao |
| ZRST..FFST, ZRVL..FFVL, ZRSV..FFSV, UNSV, COSV | mbbi, mbbo |
| RVAL, NOBT, MASK, SHFT | mbbi, mbbo, mbbiDirect, mbboDirect |
| B0..B1F (writable on mbboDirect) | mbbiDirect, mbboDirect |
| PROC (writing it processes the record) | all served records |
| CALC, A..L (writable), INPA..INPL | calc, calcout |
| OCAL, OOPT, DOPT, OVAL, PVAL, ODLY | calcout |
| SELN (writable), SELM, SELL | fanout, dfanout, seq |
| DO0..DOF, DLY0..DLYF (writable), DOL0..DOLF, LNK0..LNKF | seq |
| INP / OUT, DOL, OMSL (link text) | input / output records |

Structure and NTNDArray records have no CA representation: they are
PVA-only components (they need `PARAS_PROTO_PVA=y`), and in an image with
both protocols CA does not serve them (a search gets no answer, or
NOT_FOUND when the client asks for a reply).

## Writes

Only `VAL` is writable. A put goes through `PARASIOC::put()`, exactly like a
PVA put: write, process, forward link. Conversions follow EPICS: a string
put to a bo selects the state by name, a double put to a longout truncates.
A put with more elements than the channel holds (a waveform beyond NELM, or
more than one element to a scalar) is refused with ECA_BADCOUNT and nothing
is written; over PVA it is refused likewise. A request larger than the
server's largest message closes that client's connection, as EPICS RSRV does;
the IOC and other clients carry on. `caput -c` (put with
completion) replies when processing is done; records with asynchronous device
support are not yet handled differently.

## Monitors

Monitor events follow EPICS record semantics. `PARASIOC` decides, for every
processing (scan, forward link or put), which events it raises
(`IOC/MonitorDeadband.h`):

| Event | Raised when |
| --- | --- |
| `DBE_VALUE` | the value moved by more than MDEL since the last value event |
| `DBE_LOG` (archive) | the value moved by more than ADEL since the last log event |
| `DBE_ALARM` | STAT or SEVR changed |

MDEL and ADEL come from the database (default 0: on any change; negative:
on every processing), as in EPICS `recGblCheckDeadband`. bi/bo post value
and log events when their state changes; waveforms on every processing
(the EPICS default). A record scanned with an unchanged value therefore
posts nothing, exactly like an EPICS IOC; set `MDEL -1` for a heartbeat.

`paras::MonitorFanout` (Core/) forwards each event with its mask to the CA
server. A subscription gets an update only when the event meets its own
mask (`camonitor` asks for VALUE|ALARM, archivers for LOG). Field channels
post as EPICS fields do: `.SEVR`/`.STAT` on alarm changes, `.NORD` on value
changes, and the fixed fields (`.EGU`, `.HOPR`, ...) never.

The client's event task reads the record when it sends, so a slow client
gets the latest value, never a backlog, and record processing never waits
for the network.

The PVA server gets the same events from the fan-out (see
`docs/MONITOR_EVENTS.md`).

## Not yet supported

- Access security with INP/CALC rules, and rights that change on open
  channels (the rights are set when a channel is created, from the
  circuit's `CLIENT_NAME` and `HOST_NAME` and the IOC's `.acf`:
  docs/ACCESS_SECURITY.md).
- Writes to field channels; `DBR_PUT_ACKT`/`DBR_PUT_ACKS`.
- Server-side circuit idle timeout (as RSRV, the server relies on clients'
  echo and TCP to detect dead peers).

## Tests

| Test | What |
| --- | --- |
| `CAWireTest` | header framing, extended headers, limits, endianness |
| `CADbrTest` | all DBR layouts against the `db_access.h` structs, conversions |
| `RecordLimitsTest` | display/control/alarm limits built from the .db fields |
| `MonitorDeadbandTest` | MDEL/ADEL, alarm events, NaN/Inf, enum/string/array rules |
| `CAPVAEndToEndTest` (`tests/capva_e2e_test.py`) | the CA suite against the combined IOC, then PVA reads, CA<->PVA puts and monitors, scanner updates and MDEL on both, PVA-only structure records (with `tools/pva_client.py`) |
| `CAEndToEndTest` (`tests/ca_e2e_test.py`) | the server over loopback with `tools/ca_client.py`: beacons, search, EPICS-golden DBR_CTRL values, field channels, puts, monitors (including scan and forward-link updates through the fan-out), MDEL/ADEL, error paths, 10 concurrent clients |

`tools/ca_client.py` is also a small `caget` for machines without EPICS:
`python3 tools/ca_client.py -d DBR_CTRL_DOUBLE MY:AI`.
