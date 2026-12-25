<p align="center"><img src="../../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PVAServerDemo

This directory is the simulator/application layer for the OS-agnostic PVA implementation.

It intentionally reuses the PVA protocol and OSAL implementation from the parent project.
No protocol implementation is duplicated here.

## Architecture

    PVAServerDemo
          |
          +-- PVDatabase / DBParser / PVRecordFactory
          |
          +-- PVAUDP
          |     +-- UDP discovery/search
          |     +-- TCP listener
          |
          +-- PVAConnection
          |
          +-- OSALSocket
                 |
                 +-- Linux

The same application layer is intended to run later with the FreeRTOS OSAL backend.

## Build

    cd Demo/PVAServerDemo
    make

## Run

    ./PVAServerDemo

or:

    ./PVAServerDemo db/test.db

Default PVA ports:

* UDP discovery: 5076
* TCP: 5075

## Development direction

The next refactoring step is to separate the generic server lifecycle from `PVAUDP`, eventually giving:

    PVAServer
      +-- PVADiscoveryServer
      +-- PVATcpServer
      +-- PVAConnectionManager
      +-- PVDatabase

The protocol classes remain OS-independent and only OSAL supplies the operating-system/network implementation.

## V17 DBD-driven device support

The build generates `build/<OS>/parasSupport.dbd` from the selected device-support
components (see `../../docs/BUILD_CONFIGURATION.md`). From the project root:

```sh
./build/LINUX/PVAServerDemo tests/db/scanner_test.db build/LINUX/parasSupport.dbd
```

The second argument is optional and defaults to the generated DBD of the
build the binary came from (a path relative to the project root). See `../../docs/reports/V17_DBD_DATABASE.md` for the supported DBD
subset, registration model, and compatibility boundaries.
