# PARAS applications: core libraries, TOPs and xxxApps

PARAS is laid out like EPICS. The **core** is its own repository: it builds the
libraries, the headers and the standard tools. Applications live in their own
**TOP** folders, with their own repositories, Makefiles, versions and tests. A
TOP's `configure/RELEASE` points at the core it uses, just as an EPICS TOP
points at EPICS base. Each `xxxApp` folder builds its own program, for example
the gateway IOC or a board IOC. They do not all run `CAPVAServerDemo`.

```
PARAS/ (core)                          paras-gateway/ (a TOP)
  lib/LINUX/  libparas-core   .so .a     configure/  RELEASE (PARAS = ../PARAS)  CONFIG_SITE
              libparas-client .so .a                 CONFIG  RULES_APP  RULES_TOP
              libparas-server .so .a     GatewayApp/ Makefile  src/  Db/
  include/paras/<dir>/*.h                iocBoot/iocGateway/st.cmd
  include/os/LINUX/paras_config.h        tools/  tests/  VERSION  README.md
  cfg/LINUX.mk   (flags for Apps)        bin/LINUX/gateway        (make)
  bin/LINUX/  paras-ioc, paras-pvget ... dist/paras-gateway-1.0.1-LINUX.tar.gz  (make dist)
  dbd/parasSupport.dbd
```

## 1. The core libraries

`make OS=LINUX PARAS_CONFIG=<preset>` builds the core's libraries. Use
`config/gateway.config` for PVA, SPVA, CA and the client.

| Library | Contents | Needs |
|---------|----------|-------|
| `libparas-core` | OSAL, logging, the pvAccess codec, the CA wire format, and the TLS parts shared by server and client (SPVA builds) | system libraries, OpenSSL with SPVA |
| `libparas-client` | The PARAS client (PVA, CA), and the certificate-status monitor with SPVA | core |
| `libparas-server` | The IOC: database, records, device support, scanners, shell, PVA, SPVA and CA servers, `paras::Ioc`, `paras::iocMain`, start-up scripts | client, core |

Each library is built for development and for deployment:

- **Shared (Linux):** `libparas-X.so` → `.so.MAJOR.MINOR` → `.so.<version>`. Apps use these during development. A core rebuild reaches every App without relinking them, and patch releases keep the soname.
- **Static:** `libparas-X.a`, built on every OS. `make dist` links these. The RTOS targets use static libraries only.

Code that is shared appears **once**. An App that links server and client, such
as the gateway, gets one OSAL, one codec and one OpenSSL context. The libraries
are linked with `--no-undefined`, so each one names exactly what it needs.

The build also writes:

- `include/paras/` with the headers, `include/os/<target>/paras_config.h`
- `cfg/<target>.mk` with the flags an App needs: protocols, defines, libraries
- `bin/<OS>/` with `paras-ioc`, the client tools and the demo servers (`CAPVAServerDemo`, `PVAServerDemo`, used by application tests)
- `dbd/parasSupport.dbd`

`<target>` is the OS (`LINUX`, ...), or `FREERTOS_ZYNQMP[_<BOARD>]` for ZynqMP
boards. A TOP builds base for its target itself (section 2, "Board targets").

The objects on Linux are compiled with `-fPIC`, and one set serves both kinds of
library. After updating from an older tree, run `make clean` once.

## 2. A TOP and its Apps

```sh
PARAS/tools/makeApp.py -t ioc llrf ~/work/linac     # TOP + llrfApp + iocBoot/iocllrf/st.cmd
cd ~/work/linac && make                            # bin/LINUX/llrf (shared libraries)
cd iocBoot/iocllrf && ../../bin/LINUX/llrf st.cmd  # run
make dist                                          # dist/linac-0.1.0-LINUX.tar.gz (static)
```

`makeApp.py -t ioc NAME [TOP]` writes the TOP skeleton the first time:

- `Makefile`, `VERSION`, `.gitignore`
- `configure/` with `RELEASE` pointing at this core

It then adds `NAMEApp/`, which holds:

- `Makefile`
- `src/NAMEMain.cpp`
- `Db/NAME.db`

and `iocBoot/iocNAME/st.cmd`. It never overwrites an existing file.

| `-t` | gives |
|---|---|
| `ioc` (default) | an IOC App: `src/NAMEMain.cpp`, `Db/NAME.db`, `st.cmd` |
| `app` | an App with its own support library and device support (DTYP `"NAME"`) |
| `driver` | an App with a hardware driver (`paras::Driver`, DTYP `"Driver"`), its sim model and test, board files (5.1.0) |
| `top` | only the TOP skeleton |
 You can
rename the folders afterwards; for example, the gateway uses `GatewayApp` and
`iocGateway`.

Licence: every file it writes starts with `SPDX-License-Identifier:
LicenseRef-PARAS`, and a new TOP gets the core's `LICENSE` and `COPYRIGHT`.
For another licence give `--license <SPDX id>` (e.g. `--license MIT`; then add
your own `LICENSE`). In the TOP, `make check-licenses` checks that every
source file has its SPDX line (`--fix` through
`PARAS/tools/check_licenses.py --top --fix .` adds missing ones), and
`make dist` runs that check and puts the TOP's `LICENSE`, `COPYRIGHT`,
`THIRD_PARTY_NOTICES.md` and the core's licence (`notices/paras/`) into the
archive, because the programs contain the core; and paras-thirdparty's
notices (`notices/thirdparty/`) when the core's paras-thirdparty is found.

### Record types in an App

A support module may add record types of its own, not only device support
for the core's record types:

```cpp
static MyRecordSupport s_myRec;          // RecordSupport: process(), write() ...
PARAS_MODULE(my, APP_VERSION)
{
    return module.recordType("myrec", &MyRecordSupport::createRecord, &s_myRec) &&
           module.deviceSupport("devMyRec", &s_myDev);
}
```

To have a `.db` checked for misspelt fields, as EPICS does, list the type's
fields (dbCommon is added): `module.recordType("myrec", &MyRecordSupport::createRecord,
&s_myRec, "VAL INP EGU PREC KX KY")`. A `.db` that sets any other field then
fails to load (`record X: myrec has no field KXX`). Without a list the type's
fields are not checked. CA serves the type's own fields too (`caget X.KX`):
numeric fields read and write, text fields read only. A worked example is
the site's `support/bpm` (a beam position monitor record with a Soft Channel
and a simulated-electronics device support).

`createRecord` builds the record's PV structure (as
`PVRecordFactory::registerRecordType`). The .dbd then has
`device(myrec, CONSTANT, devMyRec, "My Device")`. The `irqin` record of
paras-tutorials' `IrqTutorialApp` is a complete example.

### An App with its own support library: `-t app`

`makeApp.py -t app NAME [TOP]` (as EPICS `makeBaseApp.pl -t example`) gives
an App that builds a support library and the IOC that uses it:

| In the App | Installed by `make` |
|---|---|
| `src/NAMEDevice.h/.cpp`: the device (a simulation; put the real I/O here) | |
| `src/devNAME.cpp`: device support for ai, ao, bi, bo, DTYP `"NAME"`, links `"@<device> <channel>"` | `lib/<target>/libNAMESupport.a` |
| `src/NAMEModule.cpp`: the module registration (`PARAS_MODULE`) | (in the library) |
| `src/NAMESupport.dbd`: the `device()` lines | `dbd/NAMESupport.dbd` |
| `Db/NAME.db`: example records (macros `P`, `DEV`) | `db/NAME.db` |
| `src/NAMEMain.cpp`: the IOC, adds the module | `bin/<target>/NAME` |

`iocBoot/iocNAME/st.cmd` loads `dbd/NAMESupport.dbd` and `db/NAME.db`.
Another TOP can use the support by linking `lib/<target>/libNAMESupport.a`
(`<prod>_LIBS`), adding the module (`PARAS_USE_MODULE(NAME)`,
`ioc.addModule(...)`) and loading the `.dbd`.

```sh
PARAS/tools/makeApp.py -t app psu ~/work/psu
cd ~/work/psu && make
cd iocBoot/iocpsu && ../../bin/LINUX/psu st.cmd
paras-pvput psu:CURR:SP 12.5 ; paras-pvget psu:CURR     # 12.49...
```

### An App with a hardware driver: `-t driver`

`makeApp.py -t driver NAME [TOP]` (PARAS 5.1.0) gives an App built around a
`paras::Driver` (docs/HAL.md): the model for real hardware, with registers,
an interrupt, an acquisition task and `I/O Intr` records. It needs no device
support of its own: the records use the core's DTYP `"Driver"`.

| In the App | |
|---|---|
| `src/NAMEDriver.h` | the register map (`namespace reg`), board keys and parameters, documented |
| `src/NAMEDriver.cpp` | the driver: `init()` maps the registers (no waiting), `start()` attaches the interrupt and starts the acquisition task (OSAL, priority Acquisition 80); the ISR acknowledges the device and signals an event; the task reads the block, `set*()`, `publish()`; `writeInt32()` checks and programs RUN and GAIN; a timeout alarm when RUN is set and no data comes; polling when the board file has no `irq` |
| `src/NAMESim.cpp` | sim model `NAME-sim` for the HAL sim backend: the device in software (registers, a level interrupt, a block every `sim.period-ms`); empty on the board |
| `src/NAMEMain.cpp` | the IOC; registers the driver type before `st.cmd` runs |
| `test/NAMEDriverTest.cpp` | the driver against the model: interrupt mode, polling mode, refused writes, the timeout alarm (`make test`) |
| `Db/NAME.db` | RUN, GAIN, VALUE, WAVE, COUNT, IRQS, MISSED, ID, MODE, STATUS (macros `P`, `DRV`, `NELM`) |
| `iocBoot/iocNAME/` | `st.cmd` (`halLoadBoard("$(IOCBOOT)/$(BOARD=nohw.hal)")`), `board.hal` (the board's address and interrupt), `nohw.hal` (a PC: the sim model), `env` (`BOARD=board.hal`: the image uses the board file) |

`make` installs `lib/<target>/libNAMESupport.a` (driver and model), `db/NAME.db`
and `bin/<target>/NAME`.

One IOC can use built-in drivers and new ones together. For an IOC App `site`
in the same TOP that also runs the AXI DMA:

| Where | What |
|---|---|
| `siteApp/Makefile` | `USR_CPPFLAGS += -I$(TOP)/NAMEApp/src` and `site_LIBS = NAMESupport paras-server paras-client paras-core` |
| `siteApp/src/siteMain.cpp` | `#include "NAMEDriver.h"`; the setup function returns `NAME::registerDriver()` (built-in drivers need nothing) |
| `iocBoot/iocsite/` | one `board.hal` and one `nohw.hal` holding every device section, the built-in driver's and NAME's; `env`: `BOARD=board.hal` |
| `st.cmd` | `halLoadBoard("$(IOCBOOT)/$(BOARD=nohw.hal)")`, then each driver's `.db` with its `DRV` |

In `<prod>_LIBS` a name starting `paras-` is the core's; any other name is a
library of this TOP, built by this App or another one (5.1.1), or else of a
support module named in `configure/RELEASE` (5.6.0, below). The TOP builds
every App's libraries (`make libs` in each App) before any program (5.2.0),
so App names do not matter: `site` may use drivers from `adcApp` and
`dacApp` alike. An output array for a driver (a DAC table) is an `aao`
record with DTYP `"Driver"` (docs/HAL.md, section 4). `halLoadBoard` may also be called once per board file:
devices add up, and a device name may appear only once. The same sources build for
the board: `make OS=FREERTOS BOARD=BZ10V2`.

```sh
PARAS/tools/makeApp.py -t driver adc ~/work/adc
cd ~/work/adc && make && make test                    # adcDriverTest: PASS
cd iocBoot/iocadc && ../../bin/LINUX/adc st.cmd       # the sim model
paras-pvput adc:GAIN 3 ; paras-pvput adc:RUN 1
paras-pvget adc:COUNT adc:IRQS adc:WAVE adc:STATUS
```

To adapt it: put your register map in `NAMEDriver.h`, your address and
interrupt in `board.hal` (GIC ID = SPI + 32), what one block is in
`readBlock()`, your parameters in the constructor and `NAME.db`; keep
`NAMESim.cpp` in step so `make test` still covers the driver. Interrupt
handlers may only touch registers, atomics and `Event::signalFromIsr()`
(docs/HAL.md section 2). The name must be a C identifier and not one PARAS
uses as a namespace (`paras`, `pva`, `hal`, `std`, ...).

Record support: an App adds device support for the core's record types, and
may add record types of its own with `module.recordType()` (above; a worked
example is the bpm support module in the "custom record and device support"
guide). CA serves a new type's common fields (VAL, EGU, PREC, SEVR, ...) and,
since 5.11.0, its own numeric and text fields; declare the field names with
the four-argument `recordType()` to have a .db checked for misspelt fields.

### configure/

| File | Purpose |
|------|---------|
| `RELEASE` | `PARAS = <base>`, `PARAS_THIRDPARTY = <paras-thirdparty>`, and support modules: other TOPs this one uses, e.g. `RF_SUPPORT = $(HOME)/work/rf-support` (5.6.0; site override in `RELEASE.local`) |
| `CONFIG_SITE` | `TARGET ?= LINUX`, `TARGETS`, how base is built (`PARAS_BASE_CONFIG`, `PARAS_BASE_OPTIONS`, `PARAS_BASE_BUILD`), `PARAS_LINK ?= shared`, `ZYNQMP_ENTROPY`, compiler flags (`CONFIG_SITE.local`) |
| `CONFIG` | reads both and base's `cfg/<target>.mk`; the command that builds base for the target |
| `RULES_APP` | rules of an `xxxApp/Makefile`, host programs and board images |
| `RULES_TOP` | the TOP Makefile: `paras-base`, `check-modules`, every `*App`, `envPaths`, `test`, `run-qemu`, `clean`, `dist` |

`make` in the TOP builds PARAS base for the target first (it rebuilds only
what changed there), then the Apps. The App points at base, not the other
way round: base knows nothing about Apps or about paras-thirdparty.

### An App Makefile

```make
TOP = ..
include $(TOP)/configure/CONFIG

PROD_IOC = gateway                      # an IOC; PROD = ... for other programs
gateway_SRCS = gatewayMain.cpp gatewayModule.cpp DevGateway.cpp
gateway_LIBS = paras-server paras-client paras-core   # default for PROD_IOC
                                                      # (PROD: paras-client paras-core)
gateway_SYS_LIBS = -lfoo                # other libraries
DB  = tifr_gateway.db                   # Db/ -> $(TOP)/db
DBD = gateway.dbd                       # src/ -> $(TOP)/dbd
TESTS = $(TOP)/tests/gateway_test.py    # make test (TOP, BIN, PARAS in the environment)

include $(TOP)/configure/RULES_APP
```

Other variables:

| Variable | Purpose |
|---|---|
| `LIBRARY = Name` with `Name_SRCS` | A static library in `$(TOP)/lib/<target>/libName.a`, for other projects (for example a Qt GUI). A program may list it in its `_LIBS`. |
| `INC = a.h b.h` | Headers in `src/` installed to `$(TOP)/include` (5.6.0). Other Apps of the TOP, and TOPs that use this one as a support module, include them without `USR_CPPFLAGS`. |
| `TESTPROD = X` with `X_SRCS` | A test program, built into `O.<target>/` for `make test` only. Its sources may live outside `src/`, for example `test/X.cpp`. |
| `TEST_TARGETS = test-a test-b` | The App's own test targets, which `make test` runs as well |
| `USR_CPPFLAGS`, `USR_CXXFLAGS`, `<prod>_SYS_LIBS` | Optional libraries found by the App's Makefile (the archiver's MongoDB and HDF5) |

Objects go to `O.<target>/` and programs to `$(TOP)/bin/<target>/`. The static
variant uses `O.<target>-static/` and `bin/<target>-static/`.

**Linking:**

- **Shared:** the program finds the core through an rpath to `<core>/lib/<target>`. The libraries find each other through `$ORIGIN`.
- **Static (`make dist`):** the core's `.a` files plus `-static-libstdc++ -static-libgcc`. libc and OpenSSL stay shared, so the program runs on any host of the same OS without the core or a matching compiler. The archive's programs are stripped of debug information; use `DIST_STRIP=NO` to keep it.

### An App's main

An App's own device support is a **support module** (`ParasModule.h`). Its
main adds the module and hands over to `paras::iocMain`:

```cpp
#include "ParasIoc.h"
PARAS_USE_MODULE(gateway);

int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) {
        return ioc.addModule(PARAS_MODULE_REF(gateway));
    });
}
```

The module itself registers its implementations and their DBD lines:

```cpp
PARAS_MODULE(gateway, APP_VERSION)
{
    module.deviceSupport("devAiGateway", &s_ai);                   // ... every record type
    module.dbd("device(ai, CONSTANT, devAiGateway, \"Gateway\")");
    return true;
}
```

### Board targets

`make OS=FREERTOS BOARD=<board>` with `BOARD=QEMU`, `BZ10V2` or `ZCU216` (any
case; needs `PARAS_THIRDPARTY` in `configure/RELEASE`). The same words as
PARAS base and paras-thirdparty use (5.8.0). Libraries and programs go to the
folders `FREERTOS_ZYNQMP`, `FREERTOS_ZYNQMP_BZ10V2` and `FREERTOS_ZYNQMP_ZCU216`,
the names `TARGET=` and `TARGETS` in `configure/CONFIG_SITE` use:

```sh
make OS=FREERTOS BOARD=BZ10V2
#  1. paras-thirdparty: make platform BOARD=bz10v2      (if zynqmp/build-bz10v2 is missing)
#  2. PARAS base: lib/FREERTOS_ZYNQMP_BZ10V2, cfg/FREERTOS_ZYNQMP_BZ10V2.mk, libparas-start.a
#  3. each PROD_IOC -> bin/FREERTOS_ZYNQMP_BZ10V2/<ioc>   (one ELF, the files below inside)
#  4. bin/FREERTOS_ZYNQMP_BZ10V2/<ioc>.boot/BOOT.BIN and notices/
make OS=FREERTOS BOARD=QEMU && make run-qemu OS=FREERTOS BOARD=QEMU IOC=<ioc>
```

The image's read-only file system, `/paras`:

| In the image | From |
|---|---|
| `st.cmd` | `iocBoot/<ioc dir>/st.cmd` (`<ioc dir>` = `<ioc>_IOCBOOT`, default `ioc<ioc>`); `< envPaths` reads `/paras/envPaths` |
| `envPaths` | generated: `TOP=/paras`, `ARCH=<target>` |
| `db/`, `dbd/` | `$(TOP)/db`, `$(TOP)/dbd` |
| `env` | `iocBoot/<ioc dir>/env`: `NAME=VALUE` lines set before start |
| `board.hal` | `iocBoot/<ioc dir>/board.hal`; `st.cmd` loads it with `halLoadBoard("$(IOCBOOT)/board.hal")` |
| `id/` or `id.pem` | `<ioc>_ID`, or `iocBoot/<ioc dir>/id/` (`key.pem cert.pem ca.pem`) or `id.pem`: Secure PVA identity. The key must not be encrypted; keep images with a key private. |

The App's `main()` is compiled as `paras_app_main`; base's
`libparas-start.a` owns `main()`, brings the network up and calls it with
`/paras/st.cmd`. `ZYNQMP_ENTROPY` (`jitter-test` default in QEMU, `none` on
boards, `trng` with `ZYNQMP_TRNG_BASE`, `adc`) picks the Secure PVA entropy
source. `make test` is for the host target; board images are tested on the
board or in QEMU. Programs in `PROD` are linked as images too, without a file
system.

BOOT.BIN holds the FSBL, the bitstream and the image. By default they are the
board's files in paras-thirdparty `zynqmp/vendor/<board>`. For your own
Vivado design, take the `.bit` (and, when its PS configuration differs, an FSBL
built from its Vitis export with paras-thirdparty `zynqmp/scripts/build-fsbl.sh`)
into the TOP and name them in `configure/CONFIG_SITE`, relative to the TOP:

```make
ZYNQMP_BIT  ?= hw/design_2_wrapper.bit     # or none: PL left unconfigured
ZYNQMP_FSBL ?= hw/fsbl.elf                 # optional
ZYNQMP_PMUFW ?=                            # optional; none to leave it out
```

or per IOC in its App Makefile (`<ioc>_BIT = ...`). BOOT.BIN is rebuilt when
the file changes.

### Libraries from another TOP: support modules (5.6.0)

As in EPICS, a TOP uses another TOP by naming it in `configure/RELEASE` (or
`RELEASE.local`). Every variable there other than `PARAS` and
`PARAS_THIRDPARTY` whose value is a TOP (a folder with `configure/`) is a
support module, searched in RELEASE order:

| | |
|---|---|
| Libraries | a name in `<prod>_LIBS` that no App of this TOP builds is taken from the first module with `lib/<target>/lib<name>.a`; it is linked before the core, so `make dist` (static) and board images link it too |
| Headers | each module's `include/` is on the include path (the module installs headers with `INC`) |
| `st.cmd` | `envPaths` sets the variable: `dbLoadDatabase("$(RF_SUPPORT)/dbd/x.dbd")`, `dbLoadRecords("$(RF_SUPPORT)/db/x.db", ...)` |
| `make dist` | the module's `db/` and `dbd/` in `modules/<VAR>/`, its LICENSE in `notices/<VAR>/`; the archive's `envPaths` points the variable there |
| Board image | the module's `db/` and `dbd/` in `/paras/modules/<VAR>/`; the image's `envPaths` points the variable there |
| Checks | `make` stops if a module is not built for the target (`check-modules`); an unknown library names the modules searched |

```make
# rf-support (a library TOP: makeApp.py -t app rfamp ~/work/rf-support)
#   rfampApp/Makefile: LIBRARY = rfampSupport, INC = rfampDevice.h, DBD, DB
make -C ~/work/rf-support                     # first, for each target used

# linac-ioc/configure/RELEASE
RF_SUPPORT = $(HOME)/work/rf-support

# linac-ioc/siteApp/Makefile
site_LIBS = adcSupport rfampSupport paras-server paras-client paras-core
#            this TOP   RF_SUPPORT

# linac-ioc/siteApp/src/siteMain.cpp
#   PARAS_USE_MODULE(rfamp);  ...  return adc::registerDriver() && ioc.addModule(PARAS_MODULE_REF(rfamp));
# linac-ioc/iocBoot/iocsite/st.cmd
#   dbLoadDatabase("$(RF_SUPPORT)/dbd/rfampSupport.dbd")
#   dbLoadRecords("$(RF_SUPPORT)/db/rfamp.db", "P=linac:AMP:,DEV=amp1")
```

Build the module for a target before the TOP that uses it, and rebuild the
TOP after the module changes (its library is static). TOPs made before 5.6.0
get the new rules with `python3 $PARAS/tools/makeApp.py --update-rules <TOP>`:
it replaces `configure/CONFIG`, `RULES_APP` and `RULES_TOP` (keeping the
TOP's licence line, the old files saved as `*.old`) and keeps `RELEASE`,
`CONFIG_SITE` and the Apps.

### Building from an installed PARAS (libraries only)

As with EPICS base and its `INSTALL_LOCATION`, PARAS base can be built once
and installed, and Apps then only link against it: no PARAS sources, no base
compile in the TOP.

```sh
# 1. build base for every target you need (from a TOP or in base), then install it
make -C paras-testioc TARGETS="LINUX FREERTOS_ZYNQMP_BZ10V2"
make -C base/current install-base INSTALL_LOCATION=/opt/paras/5.11.0 [INSTALL_STRIP=YES]
#   /opt/paras/5.11.0: lib/<target>, include/, cfg/<target>.mk, bin/LINUX, dbd/,
#   tools/makeApp.py, templates/, INSTALLED (version and targets)

# 2. any TOP: configure/RELEASE (or RELEASE.local)
#   PARAS            = /opt/paras/5.11.0
#   PARAS_THIRDPARTY = /opt/paras/paras-thirdparty-1.0.3     (board targets)
make                                     # " PARAS base /opt/paras/5.11.0 for LINUX: libraries only (PVA CA; PARAS 5.11.0)"
make OS=FREERTOS BOARD=BZ10V2       # image + BOOT.BIN from the installed libraries
```

| `PARAS_BASE_BUILD` (configure/CONFIG_SITE) | Meaning |
|---|---|
| empty (default) | `YES` when `PARAS` is a source tree, `NO` when it is an installed PARAS |
| `YES` | build base from its sources before the Apps (refused for an installed PARAS) |
| `NO` | only link against the libraries already there; a target that is not there is an error naming the ones that are |

`cfg/<target>.mk` holds no absolute paths into the tree it came from: PARAS paths
are written as `$(PARAS)/...`, and a board target reads its compiler, include
paths, platform libraries and linker script from the TOP's paras-thirdparty
(`zynqmp/build-<board>/paras-platform.mk`), which the TOP builds when missing.
An installed PARAS is moved or copied as a whole folder. Applications made with
the installed `tools/makeApp.py` point at it.

## 3. Start-up scripts (st.cmd)

`prog st.cmd` runs an EPICS-style script (`Framework/ParasStartup.h`). The
commands before `iocInit()` configure and load. The lines after `iocInit()` are
IOC shell commands (`dbl`, `dbpr`, …). Then the interactive shell starts; to
start without it, use `prog --no-shell st.cmd`.

```
#!../../bin/LINUX/gateway
< envPaths
epicsEnvSet("EPICS_PVAS_TLS_KEYCHAIN", "$(HOME)/.config/pva/1.4/server.p12")
epicsEnvSet("EPICS_PVA_ADDR_LIST", "$(BOARD_ADDR_LIST=10.0.0.255)")
dbLoadRecords("$(TOP)/db/tifr_gateway.db", "P=LINAC:")
iocInit()
dbl
```

| Command | Effect |
|---------|--------|
| `epicsEnvSet NAME VALUE`, `epicsEnvShow [NAME]` | set or print an environment variable |
| `cd DIR`, `< FILE` | change directory (not on board images), run another script |
| `halLoadBoard FILE` | the board file (docs/HAL.md): hardware devices and their drivers, for `DTYP "Driver"` records; before those records. Use `"$(IOCBOOT)/board.hal"`: `envPaths` sets `IOCBOOT` to the iocBoot folder (`/paras` on an image) |
| `dbLoadDatabase FILE` | a `.dbd` file (`device()` lines; the core's own are built in) |
| `dbLoadRecords FILE [MACROS]` | a database, macros `"P=X:,R=1"` |
| `xxx_registerRecordDeviceDriver(pdbbase)` | accepted for EPICS compatibility; nothing to do |
| `iocInit` | start: records, scanners, PVA/SPVA/CA servers |
| the application's own (e.g. `seqLoad FILE [MACROS]` in paras-sequencer) | added by the App with `Ioc::addStartupCommand` (below) |

**Syntax** is the same as iocsh:

- `name(arg, "arg")` or `name arg "arg"`
- `#` starts a comment
- `$(NAME)`, `${NAME}` and `$(NAME=default)` come from the environment; nested `$()` is not supported

Other commands before `iocInit()` are reported and skipped, as iocsh does. A
failing `halLoadBoard`, `dbLoadRecords`, application start-up command or
`iocInit` stops the IOC.

**An application's own start-up commands.** In EPICS any registered iocsh
command can run before `iocInit`. A PARAS App adds the ones that must, in the
`iocMain` setup function (it runs when the script first needs the IOC):

```cpp
return paras::iocMain(argc, argv, [](paras::Ioc& ioc) {
    return ioc.addModule(PARAS_MODULE_REF(mymodule)) &&
           ioc.addStartupCommand("myLoad", "myLoad FILE [MACROS]",
               [&ioc](const std::vector<std::string>& args) {
                   /* read args[1], then ioc.loadDatabaseText(...) */
                   return 0;                  // nonzero stops the script
               });
});
```

A support module can add them in its `PARAS_MODULE` function through
`module.ioc()`. The handler gets the arguments with `args[0]` the name.

The IOC is created at the first `halLoadBoard`, `dbLoadDatabase`, `dbLoadRecords` or `iocInit`.
Set ports and other `EPICS_*` settings before that point.

`make` writes `iocBoot/iocXxx/envPaths`, which sets `TOP`, `PARAS` and `ARCH`. In
the `dist` archive, `envPaths` sets `TOP` to `../..`, so the archive can be
unpacked anywhere.

Scripts need a file system, so they work on Linux and RTEMS. On FreeRTOS and
uC/OS-III, a board App does the same steps in code, with `paras::Ioc`
(`loadDatabase`, `start`).

## 4. Applications in their own TOPs

| TOP | App | Links | State |
|-----|-----|-------|-------|
| `paras-gateway` | `GatewayApp`: the PARAS gateway IOC ("Gateway" device support, TIFR LINAC aliases, SPVA) | server, client, core | moved out of the core |
| `paras-archiver` | `ArchiverApp`: `paras-archiver`, `paras-archive` (CLI), `paras-archive-service` (RPC, links the server), `libParasArchiveClient.a`, MASAR tools | client, core | moved out of the core (4.19.0) |
| board IOCs | `LLRFApp` (FreeRTOS image + Linux simulation) | server, core (static) | planned |
| `paras-apps` | the Qt GUIs (LlrfControl, RFControl, RFControlOperator, RunManager, TIFRLinac, SteererPanel, LlrfPanel, MasarViewer) and the ParasQt libraries; `tools/deploy.sh` for machines without Qt | client, core (`lib/LINUX`, system libraries from `cfg/LINUX.mk`) | moved out of the core (5.7.0, paras-apps 1.0.0) |

The core keeps `libparas-framework.a` (server, client and core in one archive)
and `libParasClient.a` (client and core) for existing users such as the
`examples/framework` projects. The same goes for `make install` with
`paras-framework.pc`.

## Site layout (5.9.0)

As an EPICS site keeps base, extensions, support modules and IOCs apart, a
PARAS site can be one folder (the paras site tarball sets it up this way):

```
/paras/
  RELEASE.site, RELEASE.site.pri   written by setup.sh: absolute paths of everything below
  base/PARAS-<v>, base/current     the core (current -> the version in use)
  thirdparty/paras-thirdparty-<v>  board platforms, Mbed TLS, vendor boot files
  extensions/                      paras-apps (GUIs + sims/), paras-gateway, paras-archiver
  support/                         paras-sequencer, your driver / record-support TOPs
  iocs/                            one TOP per machine area, paras-testioc
  docs/                            tutorials and examples
```

A TOP made with `makeApp.py` anywhere below `/paras` reads `/paras/RELEASE.site`
(configure/RELEASE). Build order after a change of PARAS: base, support,
iocs, extensions; every package folder has its BUILD-COMMANDS.txt.

