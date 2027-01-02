<p align="center"><img src="docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS

**Particle Accelerator Realtime Automation System**

PARAS is an EPICS-compatible control system written in C++ for accelerator controllers. One code base
provides an IOC with **pvAccess and Channel Access servers**, a **client library** for both protocols, a
**data archiver** to PostgreSQL, Redis or MongoDB (DBLayer) with MASAR snapshot retrieval and restore, and a **simulation twin** that runs beam-dynamics codes such as OPAL behind
EPICS PVs. The IOC runs on Linux and on real-time operating systems through a thin OS abstraction layer
(OSAL), and every optional part is selected at build time, as in the Linux kernel's `menuconfig`.

Standard EPICS tools talk to PARAS exactly as to an EPICS IOC: `caget`, `caput`, `camonitor` (CA) and
`pvget`, `pvput`, `pvmonitor`, `pvinfo`, `pvlist`, `pvcall` (PVA), as well as pvxs and pyepics.

## What is in it

| Part | What it does | Documentation |
| --- | --- | --- |
| **IOC** | records (`ai`, `ao`, `bi`, `bo`, `longin`, `longout`, `mbbi`, `mbbo`, `calc`, `waveform`, `structure`, ...), EPICS database files, DBD-driven device support, SCAN, FLNK, PINI, alarms, timestamps, IOC shell | [docs/EPICS_SEMANTICS.md](docs/EPICS_SEMANTICS.md) |
| **pvAccess server** | discovery, GET/PUT/MONITOR/RPC, normative types, group PVs | [docs/PVA_CLIENT_TOOLS.md](docs/PVA_CLIENT_TOOLS.md), [docs/GROUP_PV.md](docs/GROUP_PV.md) |
| **Channel Access server** | CA protocol for the same records, side by side with pvAccess | [docs/CA_SERVER.md](docs/CA_SERVER.md) |
| **Secure PVA (SPVA)** | pvAccess over TLS 1.3 with X.509 client certificates (Linux, `PARAS_PROTO_SPVA`), for the PARAS gateway | [docs/SPVA.md](docs/SPVA.md) |
| **Client library** | C++ client for CA and pvAccess (`ca://` and `pva://` names), used by the archiver | [docs/CLIENT.md](docs/CLIENT.md) |
| **Command-line tools** | `paras-caget`, `paras-caput`, `paras-camonitor`, `paras-cainfo`, `paras-pvget`, `paras-pvput`, `paras-pvmonitor`, `paras-pvinfo`, `paras-pvcall`: the EPICS tools' functions, without an EPICS installation | [docs/CLIENT.md](docs/CLIENT.md#command-line-tools) |
| **Modbus TCP** | device support `DTYP "Modbus TCP"` for ai/ao/bi/bo/longin/longout/mbbi/mbbo(Direct): any Modbus TCP device; `paras-modbus-server` device simulator | [docs/MODBUS.md](docs/MODBUS.md) |
| **StreamDevice** | device support `DTYP "stream"`: EPICS `.proto` protocol files for message-based devices over TCP (serial through a terminal server), on every OSAL port; `paras-danfysik-sim` power supply simulator | [docs/STREAM.md](docs/STREAM.md) |
| **Applications** | Own projects on the core libraries (`lib/<OS>`): **paras-archiver** (PVs to PostgreSQL, Redis, MongoDB, files or HDF5; retrieval, MASAR snapshots, restore) and **paras-gateway** (aliases of board PVs over SPVA); `tools/makeApp.py` starts new ones | [docs/APPS.md](docs/APPS.md) |
| **Simulation twin** | the Model Runner runs OPAL-T (and a mock engine) from EPICS PVs: settings, live results, diagnostics, particle snapshots, run reports | the **paras-sim** package (since 5.10.0) |
| **OSAL ports** | Linux, FreeRTOS, uC/OS-III, RTEMS 7 | [OSAL/README.md](OSAL/README.md) |
| **PARAS-FRAMEWORK** | `make install`: `libparas-framework.a`, headers, `pkg-config paras-framework`, `paras-ioc` (softIoc); `paras::Ioc` API for your own IOC; support modules (`PARAS_MODULE`) built in their own repositories | [docs/FRAMEWORK.md](docs/FRAMEWORK.md) |
| **HAL and drivers** | `paras::hal` (board files, registers, interrupts, DMA buffers with cache maintenance; backends: sim on Linux, FreeRTOS ZynqMP), `paras::Driver` + generic `DTYP "Driver"`, Xilinx AXI DMA 7.1 driver with a register-level sim model | [docs/HAL.md](docs/HAL.md) |
| **Configuration** | `make menuconfig`: choose protocols, records, device supports, services | [docs/BUILD_CONFIGURATION.md](docs/BUILD_CONFIGURATION.md) |

## Supported platforms

| OS | Build | Network stack | Status |
|---|---|---|---|
| Linux | `make OS=LINUX` | POSIX sockets | Reference platform; built and tested in CI |
| FreeRTOS | `make OS=FREERTOS` (POSIX demo); `make OS=FREERTOS BOARD=BZ10V2` (ZynqMP A53: `BOARD=BZ10V2`, `ZCU216`, `QEMU`; no Vitis) | FreeRTOS+TCP | Primary embedded target; ZynqMP image runs in QEMU, PVA (UDP and TCP search) verified with pvxs; BZ10V2 board build and SD-card BOOT.BIN without Vitis |
| uC/OS-III | `make OS=UCOS3 UCOS_ROOT=...` | host sockets (POSIX simulator) | Runs on the uC/OS-III POSIX simulator |
| RTEMS 7 | `make OS=RTEMS` | rtems-libbsd | Runs in QEMU (`aarch64/zynqmp_qemu`); discovery, GET and MONITOR verified with pvxs |

The archiver and the simulation twin run on Linux.

## Quick start (Linux)

### 1. Build with both protocols

```sh
tar -xzf PARAS-<version>.tar.gz && cd PARAS-<version>
make OS=LINUX PARAS_CONFIG=config/ca_pva.config            # IOC, servers, client, libraries, tests
```

The programs are in `build/LINUX/`: `CAPVAServerDemo` (IOC with CA and pvAccess), `PVAServerDemo`
(pvAccess only) and the command-line tools (`paras-caget`, `paras-pvget`, ...). Without `PARAS_CONFIG` the default configuration
(`config/paras.config`: pvAccess only; `config/pva.config` selects the same explicitly) is built. A one-time `make defconfig PRESET=config/ca_pva.config`
writes `.config`, the choice `make menuconfig` edits.

### 2. Run an IOC and talk to it

```sh
./build/LINUX/CAPVAServerDemo tests/db/ca_e2e.db build/LINUX/parasSupport.dbd
```

The IOC serves CA (TCP/UDP 5064) and pvAccess (TCP 5075, UDP 5076) and ends at a `paras>` shell prompt.
From another terminal, with EPICS Base tools:

```sh
caget XP:AO                 pvget XP:AO
caput XP:AO 12.5            pvput XP:AO 12.5
camonitor XP:AO             pvmonitor XP:AO
caput MBB:MBBO High         pvput MBB:MBBO value.index=2
```

In the shell: `dbl` lists the records, `dbpr XP:AO` shows one, `help` lists the commands.

Without EPICS Base, the PARAS tools do the same (built by default on Linux):

```sh
./build/LINUX/paras-caget XP:AO           ./build/LINUX/paras-pvget XP:AO
./build/LINUX/paras-caput XP:AO 12.5      ./build/LINUX/paras-pvput MBB:MBBO High
./build/LINUX/paras-camonitor XP:AO       ./build/LINUX/paras-pvinfo XP:AO
```

### 3. Archive PVs

The archiver is its own project, `paras-archiver`, built against this core
(docs/APPS.md):

```sh
cd ../paras-archiver && make          # configure/RELEASE points at this core
cat > ~/demo-archive.json <<'EOF'
{"name": "demo", "storage": {"type": "files", "directory": "/tmp/demo-archive"}, "pvs": ["XP:AO", "MBB:MBBO"]}
EOF
./bin/LINUX/paras-archiver --config ~/demo-archive.json --status-seconds 30
```

Its docs/ARCHIVER.md has the step-by-step guide (storage backends, MongoDB,
queries, running as a service, throughput).

### 4. Run a simulation

The simulation twin (Model Runner, OPAL-T and mock engines, beamlines, RFQ
AI) is the **paras-sim** package since 5.10.0. It runs against this PARAS
(built with CA as in step 1); its README goes step by step:

```sh
cd paras-sim                      # next to PARAS, or extensions/paras-sim-<v> in a paras site
make test PARAS=/path/to/PARAS    # mock engine, RFQ AI bridge (HDF5 test files: git lfs pull)
```

## Building

| Command | Result |
|---|---|
| `make OS=LINUX` | all targets of the configuration, into `build/LINUX/` |
| `make OS=LINUX PARAS_CONFIG=config/ca_pva.config` | with CA and pvAccess (`config/pva.config`: pvAccess only, `config/ca.config`: CA only) |
| `make menuconfig` / `make defconfig PRESET=...` | edit or write `.config` |
| `make OS=LINUX test` | regression tests of the configuration (tests of parts not built are reported `SKIPPED:`) |
| `make OS=LINUX check-configs` | builds the default, minimal, all-off, CA-only and CA+PVA configurations |
| `make OS=LINUX coverage` | coverage report in `coverage/` |
| `make OS=LINUX showconfig` | the resolved component selection |
| `make OS=LINUX ... archiver-info` | whether the MongoDB C++ driver was found, and where |
| `make OS=LINUX dist` | `PARAS-<version>.tar.gz` (see [docs/RELEASING.md](docs/RELEASING.md)) |
| `make OS=FREERTOS FREERTOS_ROOT=/path/to/FreeRTOS` | FreeRTOS + FreeRTOS+TCP (POSIX demo) |
| `make OS=FREERTOS BOARD=QEMU` in an App TOP | platform (paras-thirdparty), base and the IOC image for QEMU; `make run-qemu OS=FREERTOS BOARD=QEMU IOC=<ioc>` |
| `make OS=FREERTOS BOARD=BZ10V2` in an App TOP | the same for the BZ10V2 board, with the SD-card `BOOT.BIN` (`BOARD=ZCU216` for the ZCU216) |
| `make OS=FREERTOS BOARD=QEMU PARAS_THIRDPARTY=<paras-thirdparty>` | base and its demos for FreeRTOS on ZynqMP Cortex-A53 (`BOARD=BZ10V2` and `zynqmp-bootbin` for the board) |
| `make OS=UCOS3 UCOS_ROOT=/path/to/uCOS-III-Simulator` | uC/OS-III POSIX simulator |
| `make OS=RTEMS` | RTEMS 7 (defaults: `RTEMS_PREFIX=$HOME/rtems/7`, `RTEMS_BSP=zynqmp_qemu`) |

Use `BUILD_DIR=build/<name>` to keep several configurations side by side.

### Selecting components

```sh
make menuconfig                                     # interactive, writes .config
make OS=LINUX PARAS_RECORD_WAVEFORM=n PARAS_DEVICE_WAVEFORM_SOFT=n
make OS=LINUX PARAS_CONFIG=config/minimal.config
```

A component that is not selected is not compiled, linked or registered, and does not appear in the
generated DBD. A device support selected without its record support stops the build with a message.
See [docs/BUILD_CONFIGURATION.md](docs/BUILD_CONFIGURATION.md).

## Embedded targets

**FreeRTOS on ZynqMP (no Vitis):** paras-thirdparty builds FreeRTOS, FreeRTOS+TCP with the GEM
driver and the Xilinx BSP from source with `aarch64-none-elf-gcc`. An App TOP (`tools/makeApp.py`)
names PARAS and paras-thirdparty in `configure/RELEASE`; `make OS=FREERTOS BOARD=BZ10V2|ZCU216|QEMU`
there builds the platform, PARAS base for the target and the IOC image (with `st.cmd` and the
databases inside), and for a board the SD-card `BOOT.BIN` (FSBL built from paras-thirdparty's vendor
boot files). The image runs in QEMU (`xlnx-zcu102`), on the BZ10V2 and on the ZCU216. See [docs/FREERTOS_ZYNQMP_GUIDE.md](docs/FREERTOS_ZYNQMP_GUIDE.md).

**FreeRTOS on Xilinx (Vitis):** create the platform and BSP in Vitis, add the PARAS sources to the
application project, and build with `OSAL_TARGET_OS=OSAL_OS_FREERTOS`. See
[OSAL/FreeRTOS/README_FreeRTOS.md](OSAL/FreeRTOS/README_FreeRTOS.md).

**uC/OS-III:** see [OSAL/uCOS3/README_UCOS3.md](OSAL/uCOS3/README_UCOS3.md).

**RTEMS 7:** the port uses the RTEMS Classic API and rtems-libbsd; the application image includes the
database and DBD in an embedded root file system. [docs/RTEMS_GUIDE.md](docs/RTEMS_GUIDE.md) covers the
toolchain, kernel and BSP, libbsd, QEMU networking, and running and testing PARAS. Design notes:
[OSAL/RTEMS/README_RTEMS.md](OSAL/RTEMS/README_RTEMS.md).

## Architecture

```
  EPICS tools (caget, pvget, ...)    paras-archiver ──> MongoDB / files    Model Runner (paras-sim) ──> OPAL-T
              │                            │ PARAS client (CA, PVA)              │ CA (or pyepics)
              ▼                            ▼                                     ▼
   +------------------------------------------------------------------------------------------+
   | Servers    pvAccess: discovery, connections, monitors, RPC    Channel Access              |
   +------------------------------------------------------------------------------------------+
   | IOC        PARASIOC, records, scanner, FLNK, I/O Intr, alarms, timestamps                 |
   | Records    ai ao bi bo longin longout mbbi mbbo calc waveform structure ...               |
   | Devices    Soft Channel, Test Channel, Simulation, your hardware (DTYP)                   |
   | Shell      IOC shell commands                                                             |
   +------------------------------------------------------------------------------------------+
   | OSAL       tasks, mutexes, events, timer events, time, sockets                            |
   +-------------------+-------------------+---------------------+---------------------------+
   |       Linux       |     FreeRTOS      |      uC/OS-III      |          RTEMS            |
   +-------------------+-------------------+---------------------+---------------------------+
```

Only the OSAL touches the operating system. Adding an OS means implementing the OSAL headers and adding
a block to the Makefile; the rest of PARAS is unchanged. See [OSAL/README.md](OSAL/README.md).

## Repository layout

| Path | Contents |
|---|---|
| `PVA/` | pvAccess protocol, serialization, normative types, `PVDatabase`, database parser |
| `CA/` | Channel Access server |
| `IOC/` | `PARASIOC`, record instances, I/O Intr scan lists, alarms, timestamps |
| `RecordSupport/`, `DeviceSupport/` | record support (RSET) per record type; device support (DSET) |
| `Registry/`, `Scanner/`, `Shell/` | registration and the DBD loader; periodic and I/O Intr scanning; IOC shell |
| `Client/` | client library for CA and pvAccess |
| `OSAL/` | OS abstraction layer and one folder per OS |
| `Demo/` | `PVAServerDemo`, `CAPVAServerDemo`, `CAServerDemo`, tutorials |
| `config/` | component defaults and presets (`paras.config`, `pva.config`, `ca.config`, `ca_pva.config`, `minimal.config`) |
| `tests/` | unit, integration and regression tests, test databases |
| `tools/` | Python CA and pvAccess clients, `menuconfig`, coverage script |
| `docs/` | guides, validation reports and references ([docs/README.md](docs/README.md) is the index) |

## Documentation

| Document | Covers |
|---|---|
| [docs/MODBUS.md](docs/MODBUS.md) | Modbus TCP devices: record links, types and word orders, alarms, the simulator |
| [docs/HAL.md](docs/HAL.md) | HAL and driver support: board files, interrupts, DMA and caches, writing a driver, DTYP "Driver", the AXI DMA on the BZ10V2 |
| [docs/STREAM.md](docs/STREAM.md) | StreamDevice protocols: links, ports, formats, alarms, the Danfysik example and simulator |
| [docs/CLIENT.md](docs/CLIENT.md) | the client library, both providers, diagnostics |
| [docs/CA_SERVER.md](docs/CA_SERVER.md) | the Channel Access server |
| [docs/SPVA.md](docs/SPVA.md) | Secure PVA: TLS, certificates, configuration, phases |
| [docs/APPS.md](docs/APPS.md) | Applications in their own TOPs: core libraries, xxxApp, st.cmd, dist |
| [docs/SOURCE_CODE_GUIDE.md](docs/SOURCE_CODE_GUIDE.md) | source layout and main classes |
| [docs/BUILD_CONFIGURATION.md](docs/BUILD_CONFIGURATION.md) | component selection, `menuconfig`, generated `paras_config.h` and DBD |
| [docs/EPICS_SEMANTICS.md](docs/EPICS_SEMANTICS.md) | SCAN, FLNK, I/O Intr, events and other IOC behaviour |
| [docs/TIMESTAMP.md](docs/TIMESTAMP.md) | clock sources and record timestamps |
| [docs/PVA_CLIENT_TOOLS.md](docs/PVA_CLIENT_TOOLS.md) | EPICS client tools with PARAS, writing an RPC service |
| [docs/GROUP_PV.md](docs/GROUP_PV.md), [docs/STRUCTURE_RECORDS.md](docs/STRUCTURE_RECORDS.md) | group PVs and structure records |
| [docs/RTEMS_GUIDE.md](docs/RTEMS_GUIDE.md) | RTEMS installation, testing and running PARAS |
| [docs/FREERTOS_ZYNQMP_GUIDE.md](docs/FREERTOS_ZYNQMP_GUIDE.md) | FreeRTOS on ZynqMP: platform, QEMU, BZ10V2 |
| [docs/RELEASING.md](docs/RELEASING.md) | versions, release checks, archives |
| [CHANGELOG.md](CHANGELOG.md) | what changed in each release |

## Testing and CI

`make OS=LINUX PARAS_CONFIG=config/ca_pva.config test` runs the protocol, monitor, IOC, scanner, shell,
EPICS-semantics, client, archiver and simulation tests over real sockets, including hostile-input tests
for the parsers. `make OS=LINUX check-configs` builds every preset configuration. GitHub Actions
(`.github/workflows/paras-linux-ci.yml`) builds the Linux targets with zero compiler warnings allowed,
runs the tests, and enforces a minimum line and branch coverage. RTOS ports are validated on their
targets; the results are recorded in `docs/reports/`.

## Contributing

- Keep OS-specific code inside `OSAL/<OS>/`.
- New optional functionality should be a selectable component (see [docs/BUILD_CONFIGURATION.md](docs/BUILD_CONFIGURATION.md)).
- `make OS=LINUX` must stay warning-free, and the tests must pass in the preset configurations.
- Add a regression test with every fix, and an entry in [CHANGELOG.md](CHANGELOG.md).

## License

PARAS Software License Agreement: [LICENSE](LICENSE) (holders in
[COPYRIGHT](COPYRIGHT)). This tree holds only PARAS-licensed files (`make
check-licenses`). Third-party code (board vendor files, embeddedsw,
FreeRTOS+TCP, Mbed TLS) is the separate package **paras-thirdparty**, and the
kernel-module tutorials are the **paras-tutorials** TOP:
[docs/THIRD_PARTY.md](docs/THIRD_PARTY.md).
