<p align="center"><img src="../images/paras-logo.png" alt="PARAS" width="120"></p>

# V14 monitor-update fix

## Root cause

The V14 IOC had `PARASIOC::setMonitorPublisher()` and `PVAConnection::publishMonitorUpdate()`, but `PVAServerDemo` did not install the callback. Consequently, monitor START could send its initial event, while subsequent successful scanner/record processing had no route to publish monitor updates.

## Changes

1. `Demo/PVAServerDemo/PVAServerDemo.cpp`: install a `PARASIOC` monitor publisher in the demo constructor, forwarding record updates to `PVAConnection::publishMonitorUpdate()`.
2. `PVA/PVAConnection.cpp`: decode the request ID in GET DESTROY using the negotiated PVA payload byte order. This fix was present in the supplied V13 reference and is retained in the V14 port to keep request teardown consistent.

The V14 OSAL detached-task API and `PVA/PVAUDP.cpp` use of `startDetached()` are unchanged.

## Validation performed

- `make clean OS=LINUX && make OS=LINUX all` — passed.
- `make OS=LINUX test` — passed, including FrameTest (1200 complete, non-interleaved frames), ScannerServiceTest, and OSALTimerEventTest.

A live `pvxmonitor` client test was not run in this build environment. Please verify with the target environment by running the IOC and `pvxmonitor TEST:AI`; the scanner should produce subsequent monitor updates, not just the initial value.
