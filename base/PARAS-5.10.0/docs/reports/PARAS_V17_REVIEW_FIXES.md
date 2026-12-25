<p align="center"><img src="../images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS V17 review fixes

Base: `PARAS_V17_Regression_MonitorRegistry`. Findings are numbered as in the
review.

## Monitor delivery

**1. A stalled client blocked every monitor and the scanner.** Delivery is now
queued per connection. `PVAConnection::publishMonitorUpdate()` only posts into
each subscriber's `MonitorOutbox` (`PVA/MonitorOutbox.*`); a per-connection
sender task, started on the first MONITOR START, does the I/O. The process-wide
registry stores `shared_ptr<MonitorOutbox>` instead of `PVAConnection*`, so
publishers never dereference a connection and no socket I/O happens under the
registry lock. New OSAL primitive: `IEvent` (`OSAL/OSALEvent*.cpp`, Linux and
FreeRTOS).

**2. Failed sends.** Correction to the review: `sendAll()` already stopped
writing after a failure, but it did so by calling `close()` from whichever
thread failed, while the receive thread could still be using the descriptor
(a descriptor-reuse race). It now sets an atomic `streamBroken_` flag and calls
the new thread-safe `ITcpSocket::shutdown()`. Every later send fails
immediately, the receive thread wakes and exits, and only the owner closes the
socket. `PVAUDP::serviceConnection()` now destroys the connection (joining
its sender task) before closing the socket.

**3. Out-of-order updates.** Every published copy carries
`PVDatabase::nextUpdateSequence()`, taken under the record lock. The outbox
drops any update that is not newer than the last one accepted for that
request, and coalesces pending updates by merging their changed bit sets.
The MONITOR START initial event goes through the same queue. The PUT path,
`PARASIOC::processRecord()`, and the IOC `MonitorPublisher` signature all pass
the sequence number.

Coalescing means a slow client sees the latest value rather than every
intermediate one. The overrun bit set is still sent empty.

## DBD / device support

**4. Ignored `INP`.** `longin` Soft Channel now honours a CONSTANT `INP`
(`DevLonginSoft`). `DeviceSupport` has `acceptsInputLink()` /
`acceptsOutputLink()`, and `PARASIOC::initializeRecord()` rejects `INP`/`OUT`
that the bound device support would silently ignore.

**5. PV links.** `INP "OTHER:PV"` now reports that only CONSTANT links are
implemented.

**6. Atomic DBD load.** The comments are corrected, and a registration failure
during the apply pass now rolls back the mappings added by that call
(`DeviceSupportRegistry::unregisterSupport()`).

**7. Constant parsing.** `DeviceSupport/ConstantLink.*` is strict and uses the
classic locale. It accepts surrounding whitespace, a sign, and decimal digits;
it rejects hex, `inf`/`nan`, trailing text and out-of-range values.

**8. Generic records.** Untyped `SCAN`, `INP` and `OUT` fields are treated as IOC
fields, so `structure` records can be scanned.

## Smaller items

- `PARASRegistry` is now locked.
- `PARAS_registerRecordDeviceDriver()` is idempotent, returns `bool`, and
  reports rejected registrations. Both demos check the result.
- The demos' DBD error names the path tried and the usage.

## Dead code removed

- About 1,370 lines of commented-out code, mostly old copies of `handlePut`,
  `sendGetInitResponse`, `receiveNextMessage` and `writeFieldDesc`.
- Unused functions: `receiveMessage`, `receiveCreateChannel`, `receiveGet`,
  `receiveGetDestroy`, and two `sendGetValueResponse` overloads.
- Unused members `clientChannelID`, `serverChannelID` and `channelName`.
- The unused `PVASearchServer`, `Makefile2`, the empty `-IRegistry` file, the
  duplicate top-level PDF, and the `execinfo.h` include.
- Stale "next step" comments, replaced by accurate notes.

## Validation

- `make OS=LINUX clean all`: passed with no warnings.
- `make OS=LINUX test`: all 12 targets pass, including the new
  `MonitorDeliveryTest` (stalled client isolated, failed partial send stops the
  stream, stale update dropped) and the extended `DeviceSupportDBDTest`.
- ThreadSanitizer: `MonitorDeliveryTest`, `MonitorRegistryTest` and
  `PVATcpSocketIntegrationTest` are clean.
- Demo probes:
  - `longin INP "42"` loads as 42.
  - `ao INP` is rejected.
  - `ai INP "OTHER:PV"` and `"0x1A"` are rejected.
  - A `structure` record with `SCAN` loads.
  - The existing `.db` files still load.

**Not verified:**

- `OS=FREERTOS` builds (no FreeRTOS headers here): `OSALEventFreeRTOS.cpp`,
  `FreeRTOS_shutdown()`, and the per-connection sender task stack size
  (`PVA_OSAL_FREERTOS_TASK_STACK`) need checking on target.
- Testing with a live `pvxmonitor` client.

## Noted, not changed

`receiveNextMessage()` always decodes the header payload size as
little-endian and ignores the byte-order flag. That is correct for
little-endian clients only.


# Second review: monitor delivery follow-up

**1. Request-ID collisions in the outbox (high).** Both protections from the
review are applied.
- MONITOR INIT now rejects a request ID already used by any monitor or
  GET/PUT request on the connection (`PVAConnection::requestIdInUse()`). A
  monitor event carries only the request ID, so duplicates could never be
  told apart by the client. The connection is closed, consistent with the
  other protocol errors. This also stops a re-INIT of a started monitor from
  orphaning its registration.
- As defence in depth, outbox slots and registrations are keyed by
  `MonitorKey` (server channel ID, request ID), so two monitors can never
  share a slot.

**2. STOP/DESTROY vs. an update already taken (medium).** The guarantee is
defined in `MonitorOutbox.h`: once STOP, DESTROY or channel destroy returns,
nothing is being sent for that monitor and nothing will start.
- The sender now takes one update at a time and marks it in flight in the
  same critical section (`next()`).
- `forget()` removes the slot, then waits until no send for that monitor is
  in flight. That wait happens outside the registry lock and is bounded by
  the send timeout.
- Deterministic test: block the initial event, queue a second value, then
  issue STOP. STOP stays blocked until the send completes. Neither the queued
  value nor a later one is sent.
- Also new: round-robin selection, so one busy monitor cannot starve the
  others.

**3. FreeRTOS unbounded send (medium).**
- Missing `FREERTOS_SO_SNDTIMEO` is now a compile error, and a `setsockopt`
  failure is logged.
- The sender stack is configurable (`PARAS_MONITOR_SENDER_STACK_BYTES`)
  through a new `createTask(fn, name, stackBytes)` overload.
- The stack high-water mark is logged when the sender exits
  (`currentTaskStackHighWaterBytes()`).
- On Linux the stalled-reader cases are now tested on real sockets:
  - STOP and teardown each took about 1.7 s, against a 2 s send timeout.
  - A peer disconnect released the sender in about 1 ms.
- The FreeRTOS behaviour itself still needs the target checks in
  `FREERTOS_TARGET_VALIDATION.md`.

**4. Event-creation failure (lower).** `createEvent()` returns `nullptr` on
FreeRTOS semaphore failure. `MonitorOutbox` reports `valid() == false`, never
spins, and `startMonitorSender()` refuses to start, so MONITOR START fails
cleanly.

**Same pattern, not changed:** `createMutex()` on FreeRTOS still returns a
wrapper whose `lock()` is a no-op if `xSemaphoreCreateMutex()` failed, which
silently drops mutual exclusion. Fixing it means handling failure at every
mutex call site; adding `configASSERT` in the factory would be the minimal
fail-fast option.

**Validation**
- All 12 Linux tests pass.
- `MonitorDeliveryTest` passed 8 consecutive runs, plus 3 runs under
  ThreadSanitizer with no warnings.
- `MonitorRegistryTest` is clean under ThreadSanitizer.
- `check-configs` builds the default, minimal and all-off configurations.
- The FreeRTOS OSAL files touched here were syntax-checked against stub
  FreeRTOS headers only. That is not a substitute for a target build.
