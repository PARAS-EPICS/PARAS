<p align="center"><img src="../images/paras-logo.png" alt="PARAS" width="120"></p>

# FreeRTOS target validation for monitor delivery

The Linux tests (`MonitorDeliveryTest`, part 7) prove the following on real
sockets:

- A client that stops reading can block STOP and connection teardown for at
  most the send timeout (2 s).
- A client that disconnects while the sender is blocked releases it at once.

FreeRTOS+TCP could not be compiled in this environment, so the same
properties must be confirmed on the target. Record the FreeRTOS+TCP version
and the results here.

## What the code now guarantees at build time

- `OSALSocketFreeRTOS.cpp` fails to compile (`#error`) if `FREERTOS_SO_SNDTIMEO`
  is missing, so a build can no longer end up with silently unbounded sends.
  A runtime `FreeRTOS_setsockopt()` failure is logged.
- `pva::osal::createEvent()` returns `nullptr` if the semaphore cannot be
  created. `MonitorOutbox::valid()` is then false, MONITOR START fails, and
  no sender task is started.
- The sender task is created as `PVAMonitorTx` with
  `PARAS_MONITOR_SENDER_STACK_BYTES` of stack (default 8 KiB; override with
  `-D`). Client tasks keep the name `PVAClient`.

## Checks to run on the target

1. **API availability.** Confirm that the FreeRTOS+TCP version provides
   `FreeRTOS_shutdown()` and `FREERTOS_SO_SNDTIMEO`.
   - Version: ______
   - Result: ______
2. **Shutdown unblocks I/O.** Block a task in `FreeRTOS_send()` on a peer
   that does not read, call `FreeRTOS_shutdown()` from another task, and
   measure how long the blocked call takes to return.
   - Expected: prompt return. If it does not return, the send timeout still
     bounds it.
   - Result: ______
3. **Stalled client.** Monitor a 10 Hz scanned PV from a client, then
   suspend the client process (`kill -STOP`) so it stops reading.
   - Other clients' updates and the scan rate must not change.
   - Issue STOP or close the channel from another client session; it must
     complete within the send timeout.
   - Result: ______
4. **Stalled client, then disconnect.** Continue from step 3: kill the
   suspended client.
   - The connection must close.
   - `MONITOR sender exiting` must be logged.
   - The IOC must remain responsive; no task may be stuck.
   - Result: ______
5. **Teardown under stall.** With a client suspended, stop the IOC.
   - Shutdown must finish within about the send timeout per stalled
     connection.
   - Result: ______
6. **Stack sizing.** Enable `INCLUDE_uxTaskGetStackHighWaterMark`.
   - Run steps 3–4 with the largest PV in the database (for example a long
     waveform or a nested structure).
   - Read the high-water value from the `MONITOR sender exiting ... stack
     high-water=N bytes` log line.
   - Keep at least 25 % headroom, and set `PARAS_MONITOR_SENDER_STACK_BYTES`
     accordingly.
   - Result: ______
7. **Allocation failure.** Optional: with a heap-limited build, exhaust the
   heap before MONITOR START.
   - START must be rejected with "cannot start monitor sender task".
   - There must be no busy loop.
   - Result: ______
