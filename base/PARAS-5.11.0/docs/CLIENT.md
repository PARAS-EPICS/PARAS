<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS client core

`Client/ParasClient.h`: an EPICS client for any C++ application (no Qt, no
EPICS base), built on the PARAS protocol code and OSAL. Two providers behind
one API: **Channel Access** and **pvAccess**.

```cpp
#include "ParasClient.h"
using namespace paras::client;

Context ctx;                                   // EPICS_CA_* and EPICS_PVA_* environment
auto ch = ctx.channel("pva://M1R1:LLRF:FPWR");  // or "ca://...", or a plain name
ch->onConnection([](bool up) { /* ... */ });
ch->get([](const Status& s, const Data& d) {
    if(s.ok) std::printf("%g %s\n", d.value.toDouble(), d.display.units.c_str());
});
ch->put(Value(12.5), [](const Status& s) { /* processed by the IOC */ });
auto sub = ch->monitor(kEventValue | kEventAlarm, [](const Data& d) {
    /* d.value, d.alarm (severity, status, message), d.time, d.display;
       pvAccess: d.structure, the complete value */
});
```

## Choosing the protocol

| Name | Provider |
| --- | --- |
| `ca://NAME` | Channel Access |
| `pva://NAME` | pvAccess |
| `NAME` | `Config::defaultProvider`: `ca` unless set, or `PARAS_CLIENT_PROVIDER=pva` |

Both providers can be used in the same program and on the same record; a
value written over one is seen over the other. The pvAccess provider is
started on the first `pva://` channel, so CA-only programs open no extra
sockets. `Channel::protocol()` returns `"ca"` or `"pva"`.

## Channel Access

| Topic | Behaviour |
| --- | --- |
| Names | `REC`, `REC.FIELD` |
| Search | EPICS_CA_ADDR_LIST (`host[:port]` entries), EPICS_CA_AUTO_ADDR_LIST (broadcast), EPICS_CA_SERVER_PORT, EPICS_CA_MAX_SEARCH_PERIOD |
| Connection | one TCP circuit per server; metadata (units, precision, limits, enum states) fetched on connect |
| Values | numbers, strings, enum states, arrays (`Value`) |
| Put | with a callback: completes when the IOC has processed it (WRITE_NOTIFY); without: fire and forget |
| Monitors | DBE masks; re-established after every reconnect; `cancel()` or destruction stops them |
| Liveness | ECHO after 15 s of silence; a circuit silent for EPICS_CA_CONN_TMO (30 s) is dropped and its channels search again |

## pvAccess

| Topic | Behaviour |
| --- | --- |
| Search | UDP search requests to EPICS_PVA_ADDR_LIST (`host[:port]`) and, with EPICS_PVA_AUTO_ADDR_LIST, the broadcast address, on EPICS_PVA_BROADCAST_PORT (5076). The client binds a known UDP port and names it as the response port, so any EPICS server can answer |
| Secure PVA | with `EPICS_PVA_TLS_KEYCHAIN` (PARAS_PROTO_SPVA=y, Linux): searches ask for `tls`; TLS 1.3 to servers that offer it, server certificate verified and its status watched, "x509" authentication with the client's certificate. `Channel::security()` tells how a channel is connected; [SPVA.md](SPVA.md), section 2b |
| Connection | one TCP connection per server, standard handshake ("anonymous" authentication, or "x509" over TLS); on connect a GET of the whole structure gives the type and metadata. A channel without a value (an RPC service) connects too; get and put on it fail |
| Values | `Data::value`, `alarm`, `time`, `display` are filled from the normative-type fields (`value`, `alarm`, `timeStamp`, `display`, `control`, `valueAlarm`); `Data::structure` holds the complete value of any type: group PVs, NTTable, ... |
| Put | writes `value`; an `enum_t` value is written by index or by choice name (a name that is not a choice is refused with a message). Text is converted to numbers and numbers to text as the field needs |
| Monitors | the server sends only the changed fields (PARAS since 5.11.0: `value` and whatever else changed; the first update is complete); the client merges them, so every callback gets the complete current value. Event masks do not apply in pvAccess: every update is delivered |
| Monitor queue | `monitor(mask, callback, MonitorOptions{N})` asks the server to hold up to N updates for this monitor (pvRequest `record[queueSize=N]`; PARAS servers allow up to 32, pvxs and pvAccessCPP servers honour it too). Without it the server holds one. When the server's queue overflowed it merges updates and sets overrun bits: `Data::overrun` is true on that event, meaning earlier values were lost |
| RPC | `Channel::rpc(arguments, callback)`: a `Structure` argument (for example an NTURI built with `Structure::create("epics:nt/NTURI:1.0").set("query.a", Value("2"))`) and a `Structure` result |
| Liveness | a probe (ECHO) after 60 % of EPICS_CA_CONN_TMO of silence (18 s by default, at least 2 s before the timeout); the server's own probes are answered, but not the client's own answer bouncing back; a connection silent for EPICS_CA_CONN_TMO (30 s) is dropped; a dropped connection, or a channel destroyed by the server, puts its channels back to searching, and monitors come back by themselves |
| Byte order | little-endian servers (PARAS, EPICS on x86 and ARM); a big-endian server is refused with an error rather than misread |
| Messages | segmented messages are reassembled; the client announces a 1 MiB receive buffer |

### Structure

```cpp
Data d;   // from get() or a monitor of the group PV LLRF:CAV1
d.structure.typeId();                               // "llrf:cavity"
d.structure.fieldNames("measurement");              // AMPERR, PHAERR, FPWR, RPWR
d.structure.typeName("measurement.FPWR");           // "double"
d.structure.value("measurement.RPWR.value");        // a Value
d.structure.toJson();                               // the whole value as JSON
```

Paths name nested fields (`alarm.severity`, `value.labels`) and elements of
structure arrays (`positions[2].x`). Copies share their data; `set()` copies
first, so a structure built for one call can be changed for the next.

## Diagnostics

`PARAS_CLIENT_DEBUG=1` makes the pvAccess client report, on stderr, every
lost connection with its reason (`connect failed`, `no response`, `closed`,
...) and the liveness probes in both directions:

```
[paras pva client] 10.0.0.12:5075 probed us (12 bytes): answering
[paras pva client] connection 10.0.0.12:5075 down: no response
```

Secure PVA problems are always reported on stderr, once per cause and
server (an unusable keychain, a refused handshake, a refused or revoked
server certificate); `Context::tlsDescription()` gives the client's TLS
state in one line.

## Threads

Callbacks run on the client's tasks (one search task and one task per server
connection, per provider) and must not block; GUIs queue them to their own
thread.

## Command-line tools

With `PARAS_CLIENT_TOOLS=y` (the default; `make menuconfig`: Clients and tools), `make OS=LINUX`
builds `build/LINUX/paras-client` and a hard link per tool. They work like the EPICS Base tools,
over the PARAS client, with no EPICS installation:

| Tool | Does |
| --- | --- |
| `paras-caget`, `paras-pvget` | read PVs once: name and value (`-t` value only, `-a` with time stamp and alarm, `-j` the complete pvAccess value as JSON; pvget always shows the time stamp) |
| `paras-caput`, `paras-pvput` | write a PV and print the old and new values; enums by state name or index; arrays as `1 2 3`, `1,2,3` or `[1,2,3]` (`-t` new value only). Input that is not the PV's type (text for a number, an unknown state) is refused and nothing is written (exit 2). Waits until the IOC has processed the write |
| `paras-camonitor`, `paras-pvmonitor` | print every update (value, time stamp, alarm) until Ctrl-C or `-c N` updates; report disconnects |
| `paras-cainfo`, `paras-pvinfo` | protocol, access, native type, element count, units, precision, limits, enum states; pvinfo also the structure's type tree |
| `paras-pvcall` | call a pvAccess RPC service with an NTURI query: `paras-pvcall PARAS:DEMO:ADD a=2 b=3.5` |

```sh
paras-caget XP:AO MBB:MBBO              # XP:AO   12.5
paras-caput MBB:MBBO High               # Old : MBB:MBBO  Off / New : MBB:MBBO  High
paras-pvput CA:WF [1,2,3,4]             # New : CA:WF  4 1 2 3 4   (element count first, as caget)
paras-pvput XP:AO abc                   # *** not written: 'abc' is not a number
paras-pvget LLRF:CAV1                    # a group PV: printed as JSON
paras-camonitor PARAS:SIM:STATUS:S_POS   # follow a simulation run
paras-client pvget XP:AO                 # the same program, tool as first argument
```

Every tool takes `-w seconds` (wait for connection and replies, default 2), `-h` and `-V`. Names may
carry `ca://` or `pva://` to choose the protocol explicitly. The IOCs are found with the same
environment as the EPICS tools (`EPICS_CA_ADDR_LIST`, `EPICS_CA_AUTO_ADDR_LIST`,
`EPICS_CA_SERVER_PORT`, `EPICS_PVA_ADDR_LIST`, ...). Exit code 0 on success, 1 if a PV could not be
reached or an operation failed, 2 for usage errors. `pvput` writes the `value` field (the client's
put). Test: `make OS=LINUX PARAS_CONFIG=config/ca_pva.config test-client-tools`.

## Build and test

Sources: `Client/ParasClient.cpp`, `Client/ClientCA.cpp`,
`Client/ClientPVA.cpp`, `CA/CAWire.cpp`, `CA/CADbr.cpp`, the PVA codec
(`PVA/PVAWire.cpp`, `PVValue.cpp`, `TypeDef.cpp`, `BufferReader.cpp`,
`BufferWriter.cpp`, `Serialization.cpp`, `PVASearchRequest.cpp`,
`PVASearchResponse.cpp`, `BitSet.cpp`, `PVABeacon.cpp`) and the OSAL.

Tests: `make OS=LINUX test-client-ca` (CA builds) and
`make OS=LINUX PARAS_CONFIG=config/ca_pva.config test-client-pva` (CA+PVA
builds), each against a running PARAS server that is restarted once to test
reconnection. Secure PVA: `make OS=LINUX PARAS_PROTO_SPVA=y test-spva-client`
(the TLS sources `PVA/Spva/TlsContext.cpp`, `TlsSocket.cpp`, `X509Info.cpp`,
`CertStatus.cpp`, `CertStatusMonitor.cpp` and `-lssl -lcrypto` are then
part of the client).
