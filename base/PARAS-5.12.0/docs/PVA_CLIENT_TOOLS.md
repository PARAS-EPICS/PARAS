<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# EPICS client tools supported by PARAS

| Tool | What it does | Server feature | Status |
|---|---|---|---|
| `pvget`, `pvput`, `pvmonitor` | Read, write and monitor PVs | GET, PUT, MONITOR | Supported |
| `pvinfo <pv>` | Show a PV's type | GET_FIELD (0x11) | Supported |
| `pvlist` | List servers on the network | Beacons, discovery searches | Supported |
| `pvlist <server>` | List the PVs of one server | RPC to channel `server`, op `channels` | Supported |
| `pvcall <service> a=1 b=2` | Call an RPC service | RPC (0x14) | Supported for registered services |
| Put-get clients (e.g. `pvput` with readback, pvAccess `ChannelPutGet`) | Write and read the processed result in one request | PUT_GET (0x0C) | Supported |
| Array clients (pvAccess `ChannelArray`) | Read or write part of a waveform; get or set its length | ARRAY (0x0E) | Supported |
| Any client on a big-endian host | Messages in big-endian byte order | Byte-order flag of every message | Supported |

## Examples

```sh
pvinfo VAC:GAUGE1:P
pvlist
pvlist <ioc-host>:5075
pvcall PARAS:DEMO:ADD a=2 b=3.5      # example service of PVAServerDemo -> 5.5
```

## Discovery

- **Search replies.** PARAS answers searches for its records and for
  registered RPC services.
- **Discovery pings.** It also answers searches that name no PV and set the
  "reply required" flag. `pvlist` sends these pings.
- **Advertised address.** Replies advertise `0.0.0.0` (use the reply's source
  address) and the TCP port actually opened.
- **Beacons.** Beacons are sent at start and every 15 s.

| Variable | Default | Meaning |
|---|---|---|
| `EPICS_PVAS_BEACON_ADDR_LIST` | `255.255.255.255` | Space-separated beacon destinations |
| `EPICS_PVAS_BROADCAST_PORT` | `5076` | Beacon destination port |

## The `server` channel

`pvlist <server>` creates a channel named `server` and calls it with an
operation:

| Operation | Result |
|---|---|
| `channels` | All record names and RPC service names, sorted. This is the default when no operation is given. |
| `info` | Version, implementation language and product name. |

## Writing an RPC service

```cpp
#include "PVA/PVARpc.h"

class Scale : public IRpcService {
public:
    bool call(const PVValue& args, TypeDef& type, PVValue& result, std::string& error) override {
        std::string x;
        if(!rpcArgument(args, "x", x)) { error = "argument x is required"; return false; }
        rpcResultDouble(2.0 * std::strtod(x.c_str(), 0), type, result);
        return true;
    }
};

static Scale scale;
RpcServiceRegistry::registerService("MY:SCALE", &scale);   // at startup, before the PVA server runs
```

- **Arguments.** `pvcall` sends an NTURI whose `query` holds every argument
  as a string. `rpcArgument()` reads `query.<name>`, or `<name>` at the top
  level.
- **Results.** The service fills a `TypeDef` and a `PVValue`. Helpers build
  an NTScalar double, an NTScalar string, or an NTScalarArray of strings.
- **Errors.** A returned error is sent to the client as an error status.
- **Threading.** The service runs on the client's connection task, so keep it
  short.
- **Reserved name.** The name `server` is reserved.

## Other changes in this release

- **Unsupported commands.** Commands PARAS does not implement (for example
  MESSAGE) are now ignored with a warning. Previously the client was
  disconnected.
- **Size encoding.** Sizes of 254 and more (strings, arrays, waveforms) now
  follow the pvData encoding: 254 followed by a 32-bit size, and 255 for null.
  The earlier encoding used 255 as the 32-bit marker, so clients misread
  waveforms and strings of 254 elements or more.
- **Search replies.** The address and TCP port in search replies are no
  longer hard-coded.

## PUT_GET

| Subcommand | Request | Reply |
|---|---|---|
| `0x08` INIT | pvRequest | status, put type, get type (both the record type) |
| `0x00` PUT_GET | changed set + data | status, full value after processing |
| `0x40` GET_GET | — | status, current value |
| `0x80` GET_PUT | — | status, current value |
| `0x10` flag | — | destroys the request after the operation |

A PUT_GET runs the same path as a PUT (write, process, forward link) and
publishes the result to monitor subscribers.

## ARRAY

The pvRequest selects the field, e.g. `field(value)`. It must be a double or
string array (waveform).

| Subcommand | Request | Reply |
|---|---|---|
| `0x08` INIT | pvRequest | status, array type |
| `0x40` GET | offset, count (0 = to the end), stride | status, elements |
| `0x00` PUT | offset, stride, elements | status |
| `0x80` SET_LENGTH | length | status |
| `0x04` GET_LENGTH | — | status, length |
| `0x10` flag | — | destroys the request after the operation |

- **Growing.** A PUT past the end extends the array.
- **Validation.** Updates go through the record (write, process, publish), so
  NELM limits apply.

## Byte order

- **Requests.** Every TCP message is decoded in the byte order its header
  declares (flags bit 7). The decoded fields are the payload size, IDs,
  sizes, change sets (64-bit words) and all values.
- **Replies.** Replies are always little-endian, as announced in
  SET_BYTE_ORDER, and their headers say so.
- **UDP.** Search requests were already decoded in their declared order.
- **Request IDs.** These were previously read and written big-endian. That
  round-tripped for little-endian clients only by symmetry; they now follow
  the same rules as every other field.

## Not supported

- **RPC arguments.** RPC requests accept any pvData structure, including
  unions, variants and arrays. Values are converted to the PARAS value types
  (integers, doubles, strings and their arrays).
- **Arrays of other element types.** ARRAY operates on double and string
  arrays, the two array types PARAS records hold.
