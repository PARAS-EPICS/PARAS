<p align="center"><img src="../images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS V10 review fixes

## Security and data integrity
- PVA array decoders reject lengths above `PARAS_PVA_MAX_ARRAY_ELEMENTS` (default 65536) and verify minimum required encoded bytes before `resize()` / `reserve()`.
- Waveform NELM is validated by `WaveformRecordSupport::write()` before device support is called.
- Failed PUT rollback restores the old record value and calls `DeviceSupport::syncPrivateState()`; it does not invoke device `write()` a second time.

## Networking and monitors
- Each PVA connection configures the send timeout to 2000 ms.
- A failed/partial send closes the socket and marks the connection disconnected, because the stream may contain a partial frame.
- Frame-producing methods hold a recursive send lock for the whole frame; `sendAll()` also locks for safe direct calls.
- Monitor delivery is protected by the registry lock so connection teardown cannot remove/destroy a registered connection while it is being called. Send timeout bounds lock duration where the socket implementation supports it. *(Superseded in the V17 review fixes: delivery is now queued per connection and no I/O happens under the registry lock; see `PARAS_V17_REVIEW_FIXES.md`.)*
- Monitor registry mutex initialization uses C++11 thread-safe local-static initialization.
- Per-connection send mutex is deleted in the connection destructor.

## Record/device direction
- AO and LONGOUT use `OutputRecordSupport`; their processing does not call device `read()`.
- Waveforms use `WaveformRecordSupport`, with NELM validation in `write()` and output-style processing.
- Soft scalar device support no longer mirrors the full record value into a second private `PVValue`, avoiding redundant full-record copies.
- `PARASIOC` no longer emits the old `std::cout` PUT/GET diagnostics.
- Fixed `printf` argument in `PVASearchRequest.cpp` to pass `channelName.c_str()`.

## Regression tests
Run on Linux:

```bash
make clean
make OS=LINUX -j4
make OS=LINUX test
```

- `HostileInputTest`: short payload with 4.2 million declared array elements is rejected for structure, double and string arrays.
- `PVValueMergeTest`: partial array update preserves unrelated nested fields.
- `FrameTest`: 1200 concurrent PVA PUT responses with forced partial socket writes remain complete and non-interleaved.

## Known platform validation
The Linux build and tests are verified. FreeRTOS build/runtime must still be validated in the target environment. The FreeRTOS configuration must enable recursive mutexes (`configUSE_RECURSIVE_MUTEXES == 1`). If `FREERTOS_SO_SNDTIMEO` is unavailable in the FreeRTOS+TCP version, its send timeout method remains a no-op; do not claim bounded monitor-delivery time on that target until verified or an alternative bounded-send mechanism is implemented.
