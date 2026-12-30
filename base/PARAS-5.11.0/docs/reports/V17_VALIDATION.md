<p align="center"><img src="../images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS V17 validation record

Base source: uploaded `PARAS_V15_8_UDPDiscoveryIntegration.tar.xz`

## Changes

- Added compiled device implementation catalog and DBD loader.
- Added `parasSupport.dbd` declarations for the existing soft device-support implementations.
- Integrated DBD loading into `PVAServerDemo` and `PARASIOCTest` before database loading.
- Added `INP` parsing for `ai` constant input initialization, with `VAL` fallback for legacy databases.
- Added `tests/dbd_constant_input.db` and V17 usage documentation.

## Results

- `patch --dry-run -p1`: passed against the uploaded source tree.
- `make OS=LINUX -j2`: passed; both `PVAServerDemo` and `PARASIOCTest` linked.
- DBD smoke test using `tests/dbd_constant_input.db`: passed; DBD mappings loaded and `TEST:DBD:AI` initialized to 10.5.
- Legacy database smoke test using `paras_ioc_test.db`: passed; legacy records initialized and server started.
- Negative DBD test with an unknown implementation: passed; startup failed with a diagnostic and exit code 1.
- `make OS=FREERTOS -j2`: **not build-verified.** The environment lacks the configured FreeRTOS headers and the `slirp` pkg-config dependency, so the FreeRTOS sources were never compiled. Treat the FreeRTOS port as unverified until it builds on a configured host.

## Compatibility boundary

This implements a small EPICS-style DBD subset, not full EPICS Base DBD semantics. It supports `device(recordType, CONSTANT, implementationName, "DTYP")` declarations. `recordtype()`, registrars, dynamic loading, and general link semantics are not implemented.
