<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS build configuration

Every optional PARAS component is selected at build time. A component that is
not selected is not compiled or linked, is not registered at startup, and does
not appear in the generated DBD.

## Components

| Option | Component | Requires |
|---|---|---|
| `PARAS_RECORD_AI` | `ai` record support | |
| `PARAS_RECORD_AO` | `ao` record support | |
| `PARAS_RECORD_BI` | `bi` binary-input record support (NTEnum, index 0/1) | |
| `PARAS_RECORD_BO` | `bo` binary-output record support (NTEnum, index 0/1) | |
| `PARAS_RECORD_LONGIN` | `longin` record support | |
| `PARAS_RECORD_LONGOUT` | `longout` record support | |
| `PARAS_RECORD_STRINGIN` | `stringin` record support | |
| `PARAS_RECORD_STRINGOUT` | `stringout` record support | |
| `PARAS_RECORD_MBBI`, `PARAS_RECORD_MBBO` | `mbbi`, `mbbo` record support | |
| `PARAS_RECORD_MBBI_DIRECT`, `PARAS_RECORD_MBBO_DIRECT` | `mbbiDirect`, `mbboDirect` record support | |
| `PARAS_RECORD_CALC`, `PARAS_RECORD_CALCOUT` | `calc`, `calcout` record support | |
| `PARAS_RECORD_FANOUT`, `PARAS_RECORD_DFANOUT`, `PARAS_RECORD_SEQ` | `fanout`, `dfanout`, `seq` record support | |
| `PARAS_RECORD_WAVEFORM` | `waveform` record support | |
| `PARAS_RECORD_AAO` | `aao` record support (array output, as a waveform) | |
| `PARAS_RECORD_STRUCTURE` | `structure` record support | |
| `PARAS_RECORD_STRUCTURE_ARRAY` | `structureArray` record support | |
| `PARAS_RECORD_NDARRAY` | `ndarray` record support (NTNDArray images) | |
| `PARAS_DEVICE_AI_SOFT` | `devAiSoft`: ai, "Soft Channel" | `PARAS_RECORD_AI` |
| `PARAS_DEVICE_AI_TEST` | `devAiTest`: ai, "Test Channel" (probe) | `PARAS_RECORD_AI` |
| `PARAS_DEVICE_AO_SOFT` | `devAoSoft`: ao, "Soft Channel" | `PARAS_RECORD_AO` |
| `PARAS_DEVICE_BI_SOFT` | `devBiSoft`: bi, "Soft Channel"; optional CONSTANT INP 0/1 | `PARAS_RECORD_BI` |
| `PARAS_DEVICE_BO_SOFT` | `devBoSoft`: bo, "Soft Channel"; accepts Boolean enum index writes | `PARAS_RECORD_BO` |
| `PARAS_DEVICE_LONGIN_SOFT` | `devLonginSoft`: longin, "Soft Channel" | `PARAS_RECORD_LONGIN` |
| `PARAS_DEVICE_LONGOUT_SOFT` | `devLongoutSoft`: longout, "Soft Channel" | `PARAS_RECORD_LONGOUT` |
| `PARAS_DEVICE_STRINGIN_SOFT` | `devStringinSoft`: stringin, "Soft Channel" (a constant INP sets VAL) | `PARAS_RECORD_STRINGIN` |
| `PARAS_DEVICE_STRINGOUT_SOFT` | `devStringoutSoft`: stringout, "Soft Channel" | `PARAS_RECORD_STRINGOUT` |
| `PARAS_DEVICE_AI_RAW_SOFT`, `PARAS_DEVICE_AO_RAW_SOFT` | ai/ao "Raw Soft Channel" (conversion through RVAL) | the record |
| `PARAS_DEVICE_MBBI_SOFT`, `PARAS_DEVICE_MBBO_SOFT`, `PARAS_DEVICE_MBBI_DIRECT_SOFT`, `PARAS_DEVICE_MBBO_DIRECT_SOFT` | "Soft Channel" for the mbb records | the record |
| `PARAS_DEVICE_CALC_SOFT`, `PARAS_DEVICE_CALCOUT_SOFT`, `PARAS_DEVICE_FANOUT_SOFT`, `PARAS_DEVICE_DFANOUT_SOFT`, `PARAS_DEVICE_SEQ_SOFT` | "Soft Channel" for these records | the record |
| `PARAS_DEVICE_MBBI_RAW_SOFT`, `PARAS_DEVICE_MBBO_RAW_SOFT`, `PARAS_DEVICE_MBBI_DIRECT_RAW_SOFT`, `PARAS_DEVICE_MBBO_DIRECT_RAW_SOFT` | "Raw Soft Channel" for the mbb records | the record |
| `PARAS_DEVICE_WAVEFORM_SOFT` | `devWaveformSoft`: waveform, "Soft Channel" | `PARAS_RECORD_WAVEFORM` |
| `PARAS_DEVICE_AAO_SOFT` | `devAaoSoft`: aao, "Soft Channel" | `PARAS_RECORD_AAO` |
| `PARAS_DEVICE_STRUCTURE_SOFT` | `devStructureSoft`: structure, "Soft Channel" | `PARAS_RECORD_STRUCTURE` |
| `PARAS_DEVICE_STRUCTURE_ARRAY_SOFT` | `devStructureArraySoft`: structureArray, "Soft Channel" | `PARAS_RECORD_STRUCTURE_ARRAY` |
| `PARAS_DEVICE_NDARRAY_SOFT` | `devNDArraySoft`: ndarray, "Soft Channel" | `PARAS_RECORD_NDARRAY` |
| `PARAS_DEVICE_NDARRAY_SIM` | `devNDArraySim`: ndarray, "Simulation" | `PARAS_RECORD_NDARRAY` |
| `PARAS_SCANNER` | Periodic scanner. Without it, only `SCAN "Passive"` is accepted. | |
| `PARAS_SHELL` | Interactive IOC shell. Without it, the Linux demo stops on SIGINT/SIGTERM. | |
| `PARAS_CLIENT` | Client library for CA and pvAccess (`Client/`), used by the archiver and the tools. Host program part: built with `OS=LINUX`, not built for an RTOS image. | |
| `PARAS_CLIENT_TOOLS` | Command-line tools `paras-caget`, `paras-caput`, `paras-camonitor`, `paras-cainfo`, `paras-pvget`, `paras-pvput`, `paras-pvmonitor`, `paras-pvinfo`, `paras-pvcall` ([CLIENT.md](CLIENT.md#command-line-tools)). Linux; built by `make` (default goal). | `PARAS_CLIENT` |

Always built: OSAL, the record data model (PVDatabase, PVRecord, PVValue,
TypeDef, DBParser, PVRecordFactory, NTNDArray), the IOC core, the PARAS
registry and the DBD loader.

## Network protocols

| Option | Default | Builds |
| --- | --- | --- |
| `PARAS_PROTO_PVA` | y | pvAccess transport (`PVA_TRANSPORT_CPP_SOURCES`), PVAServerDemo, PARASIOCTest, the PVA tests |
| `PARAS_PROTO_CA` | n | Channel Access server (`CA/`, `Core/MonitorFanout`), CAServerDemo, the CA tests; with PVA also CAPVAServerDemo; see `docs/CA_SERVER.md` and `docs/CA_RTOS_TEST.md` |

At least one protocol must be selected; any combination works:

| Image | Command | Applications |
| --- | --- | --- |
| PVA only (default) | `make OS=LINUX` or `make OS=LINUX PARAS_CONFIG=config/pva.config` | PVAServerDemo, PARASIOCTest |
| CA only | `make OS=LINUX PARAS_CONFIG=config/ca.config` | CAServerDemo |
| PVA and CA | `make OS=LINUX PARAS_CONFIG=config/ca_pva.config` | CAPVAServerDemo (and the three above) |

`make ... test` runs the tests of whatever is selected: the PVA transport
tests with PVA, the CA tests with CA, and with both also `CAPVAEndToEndTest`
(one IOC, CA and PVA clients seeing each other's puts). CAServerDemo and
CAPVAServerDemo also start on FreeRTOS, uC/OS-III and RTEMS
(`docs/CA_RTOS_TEST.md`).

Structure, structure-array and NTNDArray records and their device supports
are served by PVA only: selecting any of them with `PARAS_PROTO_PVA=n` stops
the build (`config/ca.config` turns them off). Monitor semantics for both
protocols: `docs/MONITOR_EVENTS.md`.

The PVA/ directory holds both the data model and the pvAccess transport; the
split is made in the Makefile only, and a PVA build links exactly the same
objects in the same order as before the protocol options existed.

## Selecting components

```sh
make OS=LINUX                                       # defaults: everything on
make OS=LINUX PARAS_RECORD_WAVEFORM=n PARAS_DEVICE_WAVEFORM_SOFT=n
make OS=LINUX PARAS_CONFIG=config/minimal.config    # minimal config, no shell
make OS=LINUX showconfig                            # print the resolved selection
make OS=LINUX check-configs                         # build default, minimal, all-off, CA-only, CA+PVA
```

- **Defaults** live in `config/paras.config`.
- **Config files:** a file given with `PARAS_CONFIG` lists only the options it
  changes, using `?=`; the defaults file fills in the rest.
  `config/minimal.config` is an example.
- **Precedence:** command-line `NAME=y|n` beats the config file, which beats
  the defaults.
- **Validation:** an invalid value, a missing config file, or a device support
  selected without its record support stops the build with a message.
- **Separate trees:** use `BUILD_DIR=build/<name>` to keep builds of several
  configurations side by side.

## make menuconfig

```sh
make menuconfig                            # edit .config (starts from .config, else the defaults)
make menuconfig PRESET=config/ca.config    # start from a preset
make defconfig                             # .config = the defaults, without the menu
make defconfig PRESET=config/ca_pva.config # .config = a preset (pva.config, ca.config, ca_pva.config, minimal.config)
make check-config                          # validate the configuration in use
```

A terminal menu in the style of the Linux kernel's. It is built from the
existing files, so nothing is listed twice: sections and help text come from
`config/paras.config` (section headers and comments), dependencies and
labels from `config/components.mk` (`_REQUIRES`, `_RECORD`, `_DTYP`,
`PARAS_PVA_ONLY_OPTIONS`, `PARAS_LINUX_ONLY_OPTIONS`).

- An option whose requirements are not selected is shown as `-?-` with the
  reason (for example "needs ai record", "PVA only", "Linux only"); selecting
  it is refused. Deselecting a record also deselects its device supports, and
  the menu says which.
- At least one protocol stays selected.
- `?` shows an option's description, what it requires, what requires it, and
  its source files; `/` searches names, labels and descriptions.
- `s` saves `.config` (the previous one is kept as `.config.old`); `q` asks
  before discarding changes. After saving, `make check-config` validates the
  file with the Makefile's own rules.

`.config` lists only the options that differ from `config/paras.config`, in
the same `NAME ?= y|n` form as the presets. Builds use it when it exists;
`PARAS_CONFIG=<file>` still selects any other file, and `NAME=y|n` on the
command line still overrides single options. `.config` is not part of
release archives, and `check-configs` always uses the named files.

Keys: Up/Down or j/k move, Enter or Right opens a menu (or toggles an
option), Esc/Left/h goes back, Space toggles, y/n set, PgUp/PgDn page.

## What the build generates

| File | Content |
|---|---|
| `build/<OS>/generated/paras_config.h` | One `#define PARAS_... 0/1` per option, plus `PARAS_DEFAULT_DBD`. |
| `build/<OS>/parasSupport.dbd` | One `device(...)` line per selected device support. |

Both files are rewritten only when their content changes, so rebuilding an
unchanged configuration compiles nothing. Changing the selection recompiles
only the few files that test the macros: the registration file, `PARASIOC`,
and the demos.

The demos load the generated DBD by default. Pass a DBD path as the second
argument to use another one.

## Runtime behaviour for a missing component

| Situation | Startup message |
|---|---|
| A record type that is not built | No record support for type 'X' ... not built in this configuration |
| A DTYP with no built device support | No device support for record type 'X' with DTYP 'Y' ... |
| A periodic SCAN with `PARAS_SCANNER=n` | SCAN '...' needs the periodic scanner ... |

The generated DBD for an all-off build is empty. The loader accepts it with a
warning.

## Tests

`make test` runs every test whose components are built and prints `SKIPPED:`
for the others:

- `test-scanner` needs `PARAS_SCANNER`.
- `test-iocshell` needs `PARAS_SHELL`.
- `test-device-support-dbd` needs the default ai/ao/longin/structure record
  and device set plus the scanner.

## Adding a component

1. Add the option to `config/paras.config`.
2. Add `<OPTION>_SOURCES` (and, for device support, `_REQUIRES`, `_RECORD`,
   `_IMPL`, `_DTYP`) to `config/components.mk`, and add the option to the
   matching `*_OPTIONS` list.
3. Guard its registration in `Registry/PARASRegisterRecordDeviceDriver.cpp`
   with `#if <OPTION>`.

## Binary records (`bi` / `bo`)

`bi` and `bo` are represented as `epics:nt/NTEnum:1.0` with `value.index`
restricted to 0 or 1 and `value.choices` populated from `ZNAM` / `ONAM`
(defaults `OFF` / `ON`). `bi` is read-only to PVA clients; its Soft Channel
accepts an optional numeric CONSTANT `INP` of `0` or `1`. `bo` accepts PVA
writes of index 0 or 1; the Soft Channel acknowledges writes but does not drive
physical hardware. Hardware support can be added behind the same record-support
interface. `OUT` links and hardware I/O are not implemented by these Soft
Channel devices. Run `make OS=LINUX test-bibo` for the focused regression test.
