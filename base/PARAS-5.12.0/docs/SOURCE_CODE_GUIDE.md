<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS / PVA Source Code Guide (V14)

This guide describes the responsibilities and ownership boundaries in the V14
source tree. It is intended to complement the comments in the implementation;
it does not change runtime behavior.

## Runtime architecture

```text
PVA client
   | UDP search / TCP PVA protocol
   v
PVA/PVAUDP  ---- OSAL socket/task interfaces ---- Linux or FreeRTOS
   | accepted TCP connection -> one detached worker
   v
PVA/PVAConnection
   | GET / PUT / monitor protocol
   v
IOC/PARASIOC  ---- PVA/PVDatabase
   | record processing and device I/O
   +---- RecordSupport/
   +---- DeviceSupport/
   +---- Scanner/ScannerService
              |
              +---- successful process -> monitor publisher -> active PVA monitors
```

## Main source areas

| Area | Responsibility |
|---|---|
| `PVA/BufferReader.*`, `PVA/BufferWriter.*` | Bounded binary decoding and encoding primitives used by protocol handlers. |
| `PVA/Serialization.*` | PVA wire-level value/type serialization, changed-bit sets, and structured values. |
| `PVA/PVAUDP.*` | UDP discovery and beacon traffic, TCP listener setup, and dispatch of accepted clients. |
| `PVA/PVAConnection.*` | Per-client handshake, channels, GET/PUT/MONITOR requests, framing, and connection state. |
| `PVA/PVASearchRequest.*`, `PVA/PVASearchResponse.*` | Search packet parsing and response construction. |
| `PVA/PVDatabase.*`, `PVA/PVRecord.*`, `PVA/TypeDef.*`, `PVA/PVValue.*` | Runtime PV storage, metadata, value representation, and nested/array data. |
| `IOC/PARASIOC.*` | IOC facade for record registration, processing, GET/PUT, scanner lifecycle, and monitor publication. |
| `IOC/PARASRecordInstance.*` | Runtime binding between a parsed record, its record support, device support, and private state. |
| `RecordSupport/` | Record-type semantics: validation, processing, and delegation to device support. |
| `DeviceSupport/` | Device-facing reads/writes and implementation-specific private state. |
| `Registry/` | Registration and lookup of supported record/device types. |
| `Scanner/ScannerService.*` | Portable periodic scheduling; callbacks perform record processing. |
| `OSAL/OSALSocket*` | Platform-specific TCP/UDP socket implementation. |
| `OSAL/OSALTask*` | Joinable and detached task abstraction for Linux and FreeRTOS. |
| `OSAL/OSALMutex*`, `OSAL/OSALTimerEvent*` | Portable synchronization and timer/event primitives. |
| `Demo/PVAServerDemo/` | Demo application, database loading, and startup/shutdown sequencing. |
| `tests/` | Regression tests for framing, malformed input, value merging, scanner behavior, and OSAL timer events. |

## Important execution paths

### Client connection

1. `PVAUDP::acceptTCP()` accepts a socket and starts a detached OSAL worker.
2. `PVAUDP::serviceConnection()` owns that socket for the session lifetime.
3. `PVAConnection::handshake()` establishes PVA protocol state.
4. `PVAConnection::receiveNextMessage()` reads and dispatches complete frames until disconnect/error.
5. The worker closes and deletes the socket on exit.

The detached worker must not depend on the temporary `ITask` wrapper remaining alive. The per-connection object must not outlive its socket.

### GET and PUT

- GET takes a consistent snapshot from `PARASIOC::get()` / `PVDatabase` and serializes it in `PVAConnection`.
- PUT is decoded by the protocol layer and passed to `PARASIOC::put()`.
- `PARASIOC::put()` merges partial structured input into the current value, delegates write/process semantics to record support, and restores the prior value if the operation fails.
- Record support decides how the record maps to device support; the transport should not embed device-specific behavior.

### Scanner and monitor updates

1. `ScannerService` waits on the OSAL timer and snapshots due callbacks while holding its registry mutex.
2. It invokes callbacks without holding that mutex.
3. The IOC callback processes the record under the database's record protection.
4. `PARASIOC::processRecord()` copies the resulting value, stamps it with `PVDatabase::nextUpdateSequence()` while the record is still locked, and publishes after leaving the callback.
5. The demo connects `MonitorPublisher` to `PVAConnection::publishMonitorUpdate()`, which only queues the update in each subscriber's `MonitorOutbox`; it never sends.
6. Each connection's monitor sender task drains its outbox and sends whole TCP frames under the connection send mutex. Each monitor queues up to its pvRequest `queueSize` (default 1, at most `PARAS_PVA_MONITOR_QUEUE_MAX`); when full, a newer update replaces the newest pending one (changed bits merged, overrun bits set). An update whose sequence number is not newer than the last one accepted only adds its changed bits. See `docs/MONITOR_EVENTS.md`.

Current scan publication sends a full-value update for each successful scan. It does not yet suppress events when the value is unchanged.

## Locking and lifetime notes

- Avoid invoking scanner callbacks while holding the scanner registry mutex.
- Avoid sending monitor events while holding the PV database record lock.
- The monitor registry holds `shared_ptr<MonitorOutbox>`, never a connection pointer, so publishers cannot touch a destroyed connection. No socket I/O happens under the registry lock (lock order: registry -> outbox).
- A failed or timed-out send marks the stream broken and calls `ITcpSocket::shutdown()`. Only the owning receive thread may `close()` a socket; `PVAUDP::serviceConnection()` destroys the `PVAConnection` (joining its sender task) before closing the socket.
- A connection's outgoing frame must be serialized as one unit; locking individual socket writes is insufficient to prevent frame interleaving.
- Stop the scanner before tearing down IOC/transport state so no new scan-originated monitor events are generated during shutdown.
- `PVSnapshot::type` is a non-owning pointer to record metadata. Its validity depends on the database record outliving the snapshot's use.

## Build and test reminders

The `Makefile` selects the platform with `OS=LINUX` or `OS=FREERTOS`, and the PARAS components (record support, device support, scanner, shell) from `config/paras.config`; see `BUILD_CONFIGURATION.md`. Code that depends on an optional component must include the generated `paras_config.h` and test its `PARAS_*` macro with `#if`. Run `make check-configs` after such changes. Keep the FreeRTOS+TCP source list explicit: only the intended FreeRTOS+TCP sources and libslirp network-interface files should be compiled. Run the existing regression targets after changes to framing, locking, scanner scheduling, or OSAL task lifecycle.

Comments explain current design intent; they are not a substitute for runtime validation. In particular, Linux build success does not by itself validate the FreeRTOS configuration or timing behavior.

## IOC Shell foundation (V15.1)

`Shell/` contains an OS-independent command parser, registry, console interface,
and dispatch loop. The console is injected through `IConsole`; no Linux terminal
or FreeRTOS UART calls belong in the shell core. Built-ins currently include
`help`, `version`, and `exit` (which exits the shell only). `tests/IOCShellTest.cpp`
uses a fake console to test dispatch and quoting. The shell is not yet wired into
the application startup and does not yet implement IOC-specific commands such as
`pvlist` and `pvinfo`.
