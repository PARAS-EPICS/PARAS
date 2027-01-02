<p align="center"><img src="docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# Changelog

All notable changes to PARAS, newest first. Versions follow
[Semantic Versioning](https://semver.org): MAJOR.MINOR.PATCH (policy in
`docs/RELEASING.md`). Work not yet released is collected under
**Unreleased** and becomes the next version's notes.

The version of a build is in the `VERSION` file, in the generated
`paras_config.h` (`PARAS_VERSION`), and printed by the IOC shell's `version`
command together with the protocols built in.

## [5.12.0] - 2027-01-02

Access security: EPICS `.acf` files decide which clients may read and write
which records, over Channel Access and pvAccess. The code is documented with
Doxygen.

### Added
- **Access security** (`IOC/AccessSecurity.h`, docs/ACCESS_SECURITY.md).
  - `asSetFilename("x.acf")` and `asSetSubstitutions("A=B")` in `st.cmd`
    (or `Ioc::setAccessSecurityFile()` / `setAccessSecurityText()`); iocInit
    loads the file. A file that does not load stops iocInit, as in EPICS.
    Without a file, access security is off as before.
  - The `.acf` grammar of EPICS asLib: `UAG`, `HAG`, `ASG`, and
    `RULE(level, NONE|READ|WRITE|RPC[, TRAPWRITE])` with `UAG(...)` and
    `HAG(...)`.
  - Records choose their group with the `ASG` field (DEFAULT when empty or
    unknown). VAL is level 0 and the other fields level 1. Aliases use
    their record's group; a group PV gets the lowest access of its members.
  - Channel Access: the channel's ACCESS_RIGHTS come from the client's
    `CLIENT_NAME` and `HOST_NAME`; a refused put gets `ECA_NOWTACCESS` and a
    refused read `ECA_NORDACCESS`.
  - pvAccess: GET, MONITOR, PUT, PUT_GET and ARRAY are refused with
    "Get/Put not permitted (access security)". The user is the `ca` method's
    user (or an x509 certificate's CN) and the host is the `ca` host, else
    the client's address.
  - Not yet: `INPx`/`CALC` (accepted; a CALC rule never applies),
    `TRAPWRITE` put logging, Secure PVA `METHOD`/`AUTHORITY`/`PROTOCOL`
    rules, reloading the file, `asprules`/`ascar`/`asprobe`.
- Plain (non-Secure) PVA builds now read the client's `ca` user and host
  too (`PeerCredentials::host`), for access security.
- `make test-access-security`: `tests/AccessSecurityTest.cpp` and
  `tests/access_security_test.py` (paras-ioc, CA and PVA clients).
- **Doxygen API documentation.** Every comment in PARAS base (and in the
  site's packages) is now a Doxygen (Javadoc) comment: a `/** @file @brief */`
  block in every file, `/** @brief ... */` above classes and functions,
  `///<` after members. `make docs-api` (`tools/api_docs.py`, `Doxyfile`)
  writes the HTML pages to `build/docs/api/html`; the same target is in every
  TOP's `configure/RULES_TOP`.
- **Commenting rules** (docs/COMMENTING.md) and `make check-comments`
  (`tools/check_comments.py`): every file, type and function documented.
  Comments inside function bodies stay plain `//` comments.

## [5.11.0] - 2026-12-30

EPICS behaviour and the open to-do items found while writing the Developers
Guide. A few changes are visible to existing databases and clients; they are
marked **(behaviour)**.

### Changed
- **(behaviour)** A record defined twice is merged, as EPICS dbLoadRecords
  does: the second `record()` adds or replaces fields and info items of the
  first, in the same file or a later one. `record("*", "NAME")` adds fields
  to an existing record of any type. A different type, or `"*"` for a record
  not yet defined, is an error. Before: "Duplicate record in database" and
  iocInit failed. (`DBParser::addOrMerge`)
- **(behaviour)** A field the record type does not have is an error when the
  database loads (`<file>: record X: ai has no field FOO`), as in EPICS: a
  misspelt field was ignored silently before. The names are EPICS 7's
  (dbCommon plus the type's own fields, `IOC/EpicsFieldNames.cpp`). PARAS's
  structure types are not checked. An App record type is checked when its
  module declares its fields: `module.recordType(name, create, support,
  "KX KY ...")` (new four-argument form).
- **(behaviour)** A record never processed starts with STAT `UDF` and SEVR
  `UDFS`, INVALID by default, as EPICS dbCommon (before: NO_ALARM). `UDFS` is
  now read. A CA client sees `UDF INVALID` until the first processing (use
  PINI, as with EPICS). `tests/ca_e2e_test.py` had NO_ALARM in its EPICS
  golden values for these records; corrected.
- PVA monitor updates carry only the fields that changed since the previous
  update of the channel, as QSRV does. A 10 Hz `calc` counter: 228 bytes per
  update before, 29 now (value and timeStamp). The first update after a
  subscription is still complete.
- CA serves an App record type's own fields (`caget LINAC:BPM01.KX`):
  numeric fields read and write, text fields read only. Before, only VAL and
  the common fields answered.
- The PVA "connection closed" line is INFO when the client closed the
  session (shown with log level INFO), WARN only for a fault, and gives the
  IOC's uptime ("IOC up N s"), not the host's. No blank line after it.
- Modbus TCP and StreamDevice in a FreeRTOS image: `PARAS_TCP_CLIENT_RTOS=y`
  keeps them (experimental, not yet run on a board; the OSAL `connect()`
  exists on FreeRTOS). Default unchanged (off).

### Fixed
- Every PVA server sent the same fixed GUID in search replies and beacons, so
  clients could not tell two PARAS IOCs (or one IOC's restart) apart. The GUID
  is now made at server start from the start time, clocks and addresses, new
  for every server and start (the first 4 bytes are the start time's seconds,
  as pvxs). (`PVA/PVAUDP.cpp`, to-do #131)
- `.db` files: `alias("NAME")` inside a record and `alias("RECORD", "NAME")`
  after it were rejected; they give a record another name for PVA and CA
  channels and for links, as EPICS does. `grecord` is read as `record`.
  (`DBParser`, `PVDatabase::addAlias`, to-do #132)
- MSS and MSI links acted as MS. MSI now passes the alarm only when the
  source is INVALID; MSS also copies the source's status and message, as
  EPICS does. (to-do #127)
- ai `SMOO` was accepted but not applied. A converted value is now smoothed,
  `VAL = new*(1-SMOO) + previous*SMOO`, except on the first conversion, as
  EPICS does. (to-do #128)
- paras-apps linac slider panel: continuous up/down stopped at HOPR/LOPR and
  could step past the drive range; it now stops at DRVH/DRVL (HOPR/LOPR when
  the record has no drive range) and never writes past it. (to-do #129)
- An MS link alarm (LINK) did not clear on a record without alarm limits; it
  now follows its source at every processing.
- A device alarm whose text did not start with its condition ("no connection
  to 127.0.0.1:9101") showed `SOFT` over CA and never cleared. The text now
  gets the condition in front ("COMM: no connection ..."): CA shows `COMM`,
  and the alarm clears when the device is fine again.
- mbboDirect bit 31 (`B1F`) and RVAL bit 31 were lost on AArch64: a negative
  double was cast straight to `uint32_t` (undefined; 0 on ARM, wrapped on
  x86). New `paras::bitsOf()` in RecordFields.h, used by CA and the mbb
  record supports and Driver device support.
- `mbbMask()`: MASK `0` means "not set", as in EPICS; it is computed from
  NOBT and SHFT.
- DTYP "Driver" `mbbo` started at state 0 whatever the driver held; it now
  starts at the state of the driver's value (ZRVL..FFVL, or the number
  itself without state values).
- A driver alarm set before iocInit had PVA `alarm.status` 0 (NONE); it now
  has its condition's status (e.g. HWLIMIT: DEVICE).
- Board files: a key given twice in one `[device]` section is an error
  ("key 'irq' given twice in [q]"), not "last wins". `DeviceDesc::number()`
  leaves its output alone when it returns false, and refuses `-1`.
- FreeRTOS: `OSALDiagFreeRTOS.cpp` builds without `configUSE_TRACE_FACILITY`
  (the POSIX demo config); the `tasks` command then prints the task count
  and what to set for the list.
- `make test` after `make clean`: `test-makeapp` now builds `bin/LINUX`
  first (it stopped with "build first").
- The HAL simulator's thread is named `HalSim` (it showed as the task that
  first used the simulator, often `DrvStart`).

### Documentation
- `docs/APPS.md`: App record types are supported (a stale line said not).
- `docs/CA_SERVER.md`: a `structure` record with a scalar `value` member is
  served over CA too; NTNDArray, FTVL STRING waveforms and group PVs are PVA
  only.
- `docs/MODBUS.md`: FreeRTOS has `connect()`; how to try Modbus there.
- `OSAL/uCOS3`: the simulator's PVA latency (~100 ms for a one-shot pvget at
  100 Hz) is several socket waits of up to one tick each, not one; README
  and socket comments say so (the port's design; 1000 Hz cuts it tenfold).
- `Hal.h`: the board report is printed by `dbior`, not a `halReport` command.
- paras-asyn-port-demo: BUILD-COMMANDS copied `iocscope` into the wrong
  folder.

## [5.10.0] - 2026-12-25

### Removed
- `Sim/` (the simulation twin: Model Runner, engine adapters, beamlines,
  RFQ AI). It is now the separate package **paras-sim** (1.0.0, history
  kept), which runs against an installed or site PARAS. `make test` no
  longer has `test-sim` and `test-rfq-ai`; paras-sim's `make test` runs them.
  (`paras-danfysik-sim` and `paras-device-sim`, the device simulators of the
  core's own stream tests, stay.)

### Changed
- `make install-base` also installs `tools/ca_client.py` (paras-sim's runner
  uses it with `tools/pva_client.py`).
- `make help-sim`, README and docs point to paras-sim; `make help` lists
  paras-apps' `sims/` for the GUI simulators.

### Fixed
- TOP template `.gitignore`: `bin/`, `lib/`, `db/`, `dbd/`, `dist/` matched in
  every folder of a TOP, so a source folder named `db/` below the root (a
  test's databases, e.g. paras-sequencer's `seqApp/test/db/`) was left out
  of git. They are now anchored at the TOP root (`/db/` ...); `/include/`
  (headers a TOP installs since 5.8.0) and `configure/*.old`
  (`--update-rules` backups) are ignored too. makeapp_test checks it.
  Existing TOPs: put a `/` in front of those lines of their `.gitignore`.

## [5.9.0] - 2026-12-25

### Added
- **Site layout with one RELEASE.site.** A TOP made by `makeApp.py` reads the
  nearest `RELEASE.site` in a folder above it (up to four levels, e.g.
  `/paras/RELEASE.site` for `/paras/iocs/rfq`) before its own
  `configure/RELEASE`. The site file names PARAS, PARAS_THIRDPARTY and the
  site's packages once for every TOP; a value it sets wins over the TOP's
  RELEASE lines and over the environment, `configure/RELEASE.local` and the
  command line still win over it. Its variables are never support modules
  of a TOP (name the ones a TOP uses in its RELEASE, e.g. `SEQ = $(PSEQ)`).
  The paras site tarball (`paras-site`) uses this layout:
  `base/ thirdparty/ extensions/ support/ iocs/ docs/` (docs/APPS.md, "Site layout").
- `makeApp.py` writes `BUILD-COMMANDS.txt` into every new TOP: how to build,
  run, test, build for the boards, package and update it. It says which
  RELEASE.site a new TOP uses.

### Changed
- **Every `.db` file is in a `db/` folder** (as App sources keep theirs in
  `<App>/Db/`): `Demo/<demo>/db/`, `Demo/db/` (`paras_ioc_test.db`,
  `steerers.db`), `tests/db/` (also `spva_test.db`), `examples/.../db/`,
  `Sim/rfq_ai/db/`. Removed from the top of the tree: `test.db`,
  `test_extended.db`, `paras_full_check.db` (copies of
  `Demo/PVAServerDemo/db/` and `tests/db/`), and the older
  `Demo/paras_ioc_test.db`. The demo programs' default database and
  `ZYNQMP_ROOTFS_DB` are now `Demo/db/paras_ioc_test.db` (run from the tree
  root, as before). Docs, help, tests and scripts use the new paths.

### Fixed
- `make OS=LINUX test`: makeapp_test ran its TOPs' makes with the outer
  make's `OS=LINUX` (exported, and in MAKEFLAGS), so the board-name checks of
  5.8.0 failed there (they passed when the test was run by itself). The test
  now runs every make on a clean environment.

### Unchanged
- Existing TOPs: their `configure/RELEASE` is theirs (`--update-rules` does
  not touch it). To use a site file, add `include /paras/RELEASE.site` to
  their `configure/RELEASE.local` (the site's setup.sh does this for the
  packages in the site tarball).

## [5.8.0] - 2026-12-25

### Added
- **One way to name a board: `make OS=FREERTOS BOARD=<board>`**, the same in
  PARAS base, in every App TOP and in paras-thirdparty (1.0.3):
  `BOARD=BZ10V2`, `BOARD=ZCU216`, `BOARD=QEMU` (any case; `QEMU` is qemu-zcu102).
  - PARAS base: the board implies `FREERTOS_PORT=ZYNQMP` and
    `ZYNQMP_PLATFORM=$(PARAS_THIRDPARTY)/zynqmp/build-<board>`;
    `PARAS_THIRDPARTY` defaults to `../paras-thirdparty`, else the newest
    `../paras-thirdparty-<version>`. A missing platform names the command that
    builds it; a platform built for another board is refused.
  - App TOPs (`configure/CONFIG`): `make OS=FREERTOS BOARD=BZ10V2` builds that
    target only, like `make TARGET=FREERTOS_ZYNQMP_BZ10V2`; `make OS=LINUX`
    now also builds only LINUX when `TARGETS` lists more.
  - Wrong combinations stop with a message (`OS=LINUX BOARD=...`, an unknown
    board, `FREERTOS_PORT=POSIX` with a board). `BOARD` from the environment
    is ignored (Zephyr's west sets it).
  - Existing TOPs: `tools/makeApp.py --update-rules <TOP>` refreshes
    `configure/CONFIG` and the RULES files.

### Fixed
- App TOP rules (`RULES_APP`): a library the TOP builds itself whose name
  starts with `paras-` (paras-sequencer's `paras-seq`) was taken for a core
  library and linked as `-lparas-seq` from PARAS, failing with "cannot find".
  A library of the App (`LIBRARY`) or already built in the TOP's `lib/` now
  always comes from the TOP (since 5.2.0; makeapp_test checks it).

### Unchanged
- Folder names: `build/`, `lib/`, `bin/` and `cfg/` keep `FREERTOS_ZYNQMP`,
  `FREERTOS_ZYNQMP_BZ10V2`, `FREERTOS_ZYNQMP_ZCU216` (the names `TARGET=` and
  `TARGETS` use), so installs and TOPs built before keep working.
- `OS=FREERTOS FREERTOS_PORT=ZYNQMP ZYNQMP_PLATFORM=...` and
  `make TARGET=FREERTOS_ZYNQMP_BZ10V2` still work. The IOC shell macro
  `$(BOARD=...)` in st.cmd files (the HAL board file) is unrelated and unchanged.
- Docs, `make help`, `make help-zynqmp` and makeApp's hints use the new form.

## [5.7.0] - 2026-12-24

### Removed
- `tools/ParasQt` (the ParasQt libraries and the Qt applications: LlrfControl,
  RFControl, RFControlOperator, RunManager, LlrfPanel, SteererPanel, TIFRLinac,
  MasarViewer, LEHIPA). They are now the separate package **paras-apps**
  (1.0.0), released on its own, so a change to an application no longer
  makes a PARAS version. paras-apps builds on this PARAS through its
  `configure/RELEASE.pri`, links `lib/LINUX/libparas-client.a` and
  `libparas-core.a`, and takes the system libraries from `cfg/LINUX.mk`.
- `make install-base` no longer copies `tools/ParasQt/Apps/*/*.ini`.

### Changed
- `make help-qt` describes paras-apps; `make help` lists it with the other
  application packages. docs/APPS.md lists paras-apps as moved out of the core.
- `tools/check_licenses.py`: the Qt-module rule applies to any `.pro`/`.pri`
  (run it on paras-apps with `--top`).
- Users of the moved files: paras-gateway 1.2.2 (TIFR gateway db from
  paras-apps' `tifrlinac.ini`) and paras-archiver 1.2.2 (MasarViewer check),
  through `PARAS_APPS` in their `configure/CONFIG_SITE`.

### Unchanged
- The client and server libraries, the record support, the tools and the
  TOP templates are those of 5.6.4: an IOC or App TOP built on 5.6.4 builds
  on 5.7.0 without change. `make client-lib` (`build/<OS>/libParasClient.a`)
  remains for older users.

## [5.6.4] - 2026-12-24

### Added
- Client: `Display::description`, the record's DESC (pvAccess
  `display.description`); empty over Channel Access.
- ParasQt: `ParasPVManager::description(pv)`; `pvDisplayChanged` also fires
  when the description changes.
- LlrfControl: binary configuration. `--pack [CONFIG] [-o FILE]` writes
  `llrfcontrol.ini` and the files it names as one `llrfcontrol.bin`
  (compressed, scrambled with a built-in key, SHA-256 checksum; refused if
  edited). The operators' build (`qmake CONFIG+=llrf_binary_only`) reads
  only that file, and has no `--pack`, `--list-pvs`, `--show-pv-names` or
  built-in config folder. `qmake LLRF_CONFIG_KEY=...` sets the site key.
- LlrfControl: `--show-pv-names` (engineers) adds PV names to the tooltips.
- `llrf_lehipa-db.patch` (with the release, for the site db; replaces
  `llrf_lehipa_float-limits.patch`): DESC on all 153 live records of
  `llrf_lehipa_pv.db` and `llrf_lehipa_float.db`, plus the earlier fixes.

### Changed
- LlrfControl tooltips show the record's description instead of the PV
  name, or the row label when the record has no DESC. This covers cells,
  lamps, menus, row labels and RFControl's sliders. The status bar names
  rows ("wrote SB Setpoint: Amplitude"), and the RF confirmation no longer
  shows the PV.
- Startup errors also go to stderr.
- Qt stand-in: QByteArray members, QDataStream, QCryptographicHash,
  QRandomGenerator, qCompress, more QFile/QFileInfo.

## [5.6.3] - 2026-12-24

### Changed
- `Apps/LlrfControl` uses the LLRF board's own records (`llrf_lehipa_pv.db`,
  `llrf_lehipa_float.db`, `$(P)$(R)<name>`) instead of generated names: 81
  table rows, 512 PVs. Setpoint and button cells write `X` and show `X_RBV`
  (`rbv` option); `labels=` gives state texts for the generic Stop/Run bo
  records; the mbbo records are menus.
- Configure menu (`[configure]` in the ini: menu item = rows file): windows
  with tables like the main one. "Acquisition channels" holds the six SRAM
  channel selections `SRAM_1`..`SRAM_6` (what each channel acquires: ADC
  data, TEST1234, the SRAM ADDR ramp, CORDIC outputs, ...), moved out of the
  main table.
- The phase-rotator sliders are RFControl's: Linac `AnalogControlWindow`s
  (Assign/Release, slider, rate selector, precise steps, continuous up/down)
  with every rotator of every station assignable; selecting a station
  assigns its rotators (`follow_selection`). Configured like RFControl's
  `Ao Channel Settings.csv` (name, process PV, step, major, minor). The app
  links ParasQtLinac and carries RFControl's images (`llrfcontrol.qrc`).
- Graphs come from the SRAM channels (`SRAM_3_WAV`, `SRAM_5_WAV`,
  `SRAM_1_WAV`), each with its `SRAM_n` source menu (`source.` in `[plots]`).
- A setpoint the device refuses (the record in WRITE alarm, as in EPICS)
  shows as a red border with the reason, and in the status bar; MAJOR and
  INVALID alarm messages go to the status bar.
- `demo/`: the soft IOC runs the site db files (converted by
  `asyn2paras.py`, which is now in demo/) on simulated boards whose
  parameters are the site's asyn parameters, plus `llrfSimExtras.db` (SRAM
  waveforms, test knobs). `check_llrfcontrol_pvs.py` covers readbacks,
  slider process PVs and source menus.

### Added
- `llrf_lehipa_float-limits.patch` (with the release, for the site db):
  DRVL/DRVH/LOPR/HOPR/EGU on the rotators, `CM_G_H_RBV` reading `CM_G_H`,
  and a unique PVA group field for `SP_Q_RBV`.
- Qt stand-in: QMenuBar, QMenu, QAction, QPair, QStackedWidget, QRadioButton, `findChild`/`findChildren`,
  `Q_ENUMS`, more QFont, QLabel and QString members; the stub check
  compiles LlrfControl with the Linac headers.

## [5.6.2] - 2026-12-24

### Added
- ParasQt `Apps/LlrfControl`: LLRF control for four stations (RFQ, SB,
  DTL1&2 tank, DTL3&4 tank) in RFControl's layout. It has a table with the
  CSS LLRF panel's fields (one column per station: readbacks, setpoints
  written on Enter, ON/OFF buttons with lamps and a confirmation for RF ON,
  lock lamps, menus), graphs of Forward power, Reflected power and Pickup
  (µs axis, setpoint line, cursor readout, Hold) and the four phase rotators
  on `ParasAnalogSlider`s. Configured by `llrfcontrol.ini` and
  `llrf_table.csv`: generated PV names `LLRF:<station>:<signal>` (264), real
  names through `[pvmap]`. `--cavity`, `--list-pvs`.
- `Apps/LlrfControl/demo`: TOP with the `llrfsim` soft IOC (Linux). Four
  simulated stations: cavity filling, PI feedback, setpoint table,
  saturation, detuning drift and rotators that close or break the loop.
  `check_llrfcontrol_pvs.py` checks every PV the app uses (types too) and,
  with `--sim`, lock and unlock on each station.
- `Tests/check_llrfcontrol.sh`: compiles LlrfControl against the Qt stand-in.
- Qt stand-in: QTabWidget, QFile, QTextStream, QEvent, QKeyEvent,
  QMouseEvent, QFont, QTableWidgetItem members, and more QString, QList,
  QWidget, QLineEdit, QComboBox, QHeaderView and QPainter members.

## [5.6.1] - 2026-12-23

### Added
- ParasQt `Apps/LlrfPanel`: an operator panel for one LLRF cavity of the App
  development tutorial (ParasPVLabel read-backs, ParasPVLineEdit setpoints,
  Run/Stop, the amplitude waveform drawn from an array PV, refused-write
  reasons). `Tests/check_llrfpanel.sh` compiles it against the Qt stand-in.
- Qt stand-in (`Tests/qtstub`): QPainter, QPen, QPointF, QRectF, QPolygonF,
  QVector, `Q_PROPERTY`, QWidget painting members.

## [5.6.0] - 2026-12-23

Support modules, as in EPICS: a TOP uses another TOP's libraries, headers
and databases by naming it in `configure/RELEASE`.

### Added
- TOP template (`templates/top/configure`): every `configure/RELEASE` (or
  `RELEASE.local`) variable other than `PARAS`/`PARAS_THIRDPARTY` that names
  a TOP is a support module. A library in `<prod>_LIBS` that no App of the
  TOP builds is taken from the first module's `lib/<target>` (linked before
  the core, so static `make dist` and board images link it); each module's
  `include/` is on the include path; `envPaths` sets the variable for
  `st.cmd`; `make dist` packs the module's `db/`, `dbd/` (`modules/<VAR>/`)
  and licence (`notices/<VAR>/`); board images carry its `db/` and `dbd/`
  in `/paras/modules/<VAR>/`.
- `check-modules`: `make` stops when a module is not built for the target,
  with the command that builds it. A library found nowhere names the modules
  searched (instead of "No rule to make target").
- `INC = x.h` in an App Makefile installs headers from `src/` to
  `$(TOP)/include`, which is on the include path of every App.
- `makeApp.py --update-rules [TOP]`: an existing TOP gets this version's
  `configure/CONFIG`, `RULES_APP`, `RULES_TOP` (its licence line kept, old
  files saved as `*.old`; `RELEASE`, `CONFIG_SITE` and the Apps untouched).
- `tests/makeapp_test.py`: a support-module TOP and a TOP that uses it
  (unbuilt module refused, misspelt library, INC, envPaths, the IOC runs
  with the module's records, `make dist` with the module, `--update-rules`);
  76 checks.
- docs/APPS.md: "Libraries from another TOP: support modules".

### Notes
- The board-image part was checked with make's dry run (the staged
  `envPaths` and the module's `db/`, `dbd/` copies), not on a board.

## [5.5.6] - 2026-12-23

### Fixed
- RunManager console: a machine's Enabled box showed unticked while the
  machine was enabled. ENABLE is a bo, which pvAccess delivers as an enum
  ({index, text}); the console read it as a number or a string and got
  neither. Enum values now read as their text ("Enabled", "Disabled") in
  every console field.

## [5.5.5] - 2026-12-22

### Changed
- RunManager console: with nothing queued the sequence tree shows a hint
  ("No run queued. Queue a run... shows its steps here") instead of an empty
  pane. With paras-sequencer 0.3.1 a queued run's steps appear (Pending)
  before Start, and Breakpoint works on them before Start.
- `Tests/check_runmanager_pvs.py`: the queued run fills the tree before
  Start; the breakpoint is set before Start (94 checks, needs
  paras-sequencer 0.3.1).

## [5.5.4] - 2026-12-22

### Fixed
- RunManager console: the "RM:RUN:CTRL not found" message stayed beside
  IDLE after seqApp's run PVs connected (an empty RUN:MSG did not replace
  it). The message line now always shows RUN:MSG once run control is there.

## [5.5.3] - 2026-12-22

RunManager console with real runs (paras-sequencer 0.3.0).

### Fixed
- The console window fits the screen: it opens maximized, and the queue and
  log panes need less height, so the bottom (queue, results, log) is no
  longer cut off on a laptop or VM screen under 1000 px.

### Changed
- Demo (`tools/ParasQt/Apps/RunManager/demo`): runs are real, served by the
  seqApp with `seqRunSetup` (paras-sequencer 0.3.0); `run_demo.db`, the
  snapshot, is removed. The simulated board is linked: RF on gives field
  (AMPER), LOCK sets LOCKED, a calc counts the locked resonators. README demo
  steps: three terminals, queue `linac-turn-on`, Start, breakpoints, an error
  and Retry, `go-safe`.
- Without run control the console says to start the seqApp with
  `seqRunSetup` (paras-sequencer 0.3.0 or later).
- `runmanager.ini` and the demo settings list the sequences that exist:
  `linac-turn-on`, `go-safe`.
- `Tests/check_runmanager_pvs.py` checks a real run (queue, Start,
  breakpoint, a refused control's reason, the tree columns, DONE, counts):
  93 checks; needs paras-sequencer 0.3.0.

## [5.5.2] - 2026-12-22

### Fixed
- RunManager console, from its first run on Linux Mint: the run queue was
  too short to show more than one run (it now opens with room for several);
  "off (no EPICS_PVA_TLS_KEYCHAIN)" was shown in green as if signed in (now
  amber, "not signed in"); the Enabled box had no visible tick on the dark
  theme; long step messages and queue cells were cut off with no way to read
  them (now in tooltips).

## [5.5.1] - 2026-12-22

### Fixed
- RunManager console: every PV showed "not connected" against a seqApp
  serving pvAccess only. The PARAS client sends names without `pva://` or
  `ca://` over Channel Access unless `PARAS_CLIENT_PROVIDER` says otherwise;
  the console now sets it from `provider` in `runmanager.ini` (default
  `pva`, the seqApp's protocol) unless it is already set.

## [5.5.0] - 2026-12-22

### Added
- ParasQt `Apps/RunManager`: the RunManager console for paras-sequencer's
  seqApp. Operational strip (states with the current one lit, its commands
  allowed now, Go to Safe), subsystem tiles coloured by alarm, the selected
  machine (state, since, type, message, a button per command allowed now, a
  command line, enable), the run toolbar (Start, Pause, Resume, Step, Skip,
  Retry, Breakpoint, Run from here, Stop; enabled from `RUN:CMDS`, the risky
  ones confirmed), the sequence tree (results, durations, current step,
  breakpoints), current step, run queue (queue and remove runs) and results.
  It only reads and writes the seqApp's PVs; a refused command shows the
  seqApp's reason. Settings in `runmanager.ini`; the run PVs it expects are
  in its README (served by a later paras-sequencer; until then the console
  says run control is not available). `demo/`: a board stand-in, a snapshot
  of the run PVs and a seqApp start-up script.
- `ParasPVManager::writePVText()` (string puts; `pvWriteCompleted` carries
  the server's message) and `securityDescription()` (the client's Secure PVA
  identity, for a title bar).
- ParasQt `Tests/qtstub` and `Tests/check_runmanager.sh`: the console and
  ParasPVManager compiled against a stand-in with Qt's signatures on hosts
  without Qt. `Tests/check_runmanager_pvs.py`: the console's PV side without
  Qt, against the demo and seqApp (86 checks).

### Changed
- `ParasPVManager`: an empty array now arrives as an empty `QStringList` /
  `QVariantList` (it was dropped, so a list that became empty, such as a
  machine's allowed commands, kept its old value on screen).

## [5.4.0] - 2026-12-22

### Added
- `Ioc::addStartupCommand(name, usage, handler)`: an application's own
  start-up commands, run in `st.cmd` before `iocInit` (EPICS runs any
  registered iocsh command there). paras-sequencer's `seqLoad`, which reads
  a state machine and loads its status records, is the first user. A failing
  one stops the script, as a failing `dbLoadRecords` does. Also
  `Ioc::runStartupCommand` and `Ioc::startupCommands()`. docs/APPS.md.
- `waveform` records with `FTVL "STRING"`: an `NTScalarArray` of strings
  (`VAL`: initial elements, comma separated; at most `NELM`). pvAccess and
  Secure PVA only for now; Channel Access does not serve them yet.
- `DeviceSupport::writeError()`: why the last `write()` failed. A refused
  pvAccess PUT now carries it as the status message ("Lock not allowed in
  OFF") instead of the generic "put rejected by record or device support".
  `IProcessVariable::put(name, value, error)` (the two-argument form stays,
  and calls it); `PARASIOC` and `PVAIOCBridge` implement it.

### Tests
- StartupParseTest: application start-up commands run before `iocInit`
  with their arguments, a failing one stops the script, names are unique and
  may not shadow the script's own (31 checks).
- EpicsSemanticsTest: a refused write carries the device's reason through
  `put(name, value, error)` and the value is kept.

## [5.3.0] - 2026-12-20

### Added
- Secure PVA in the PARAS client (Linux, `PARAS_PROTO_SPVA=y`, OpenSSL), so
  ParasQt, paras-archiver, the client tools, paras-sequencer and the
  gateway's upstream side reach SPVA servers. With `EPICS_PVA_TLS_KEYCHAIN`
  (the PVXS client variable) searches ask for `tls`; the client connects
  over TLS 1.3, verifies the server certificate against the keychain's CA
  certificates (`serverAuth`, no host-name check), waits for its status to
  be GOOD when it names a status PV (signed OCSP, the server's
  `CertStatusMonitor`), closes the connection if it turns BAD, and
  authenticates as `x509`. A keychain with CA certificates only gives TLS
  without a client certificate. `EPICS_PVA_TLS_KEYCHAIN_PWD_FILE`,
  `EPICS_PVA_TLS_OPTIONS=no_revocation_check`, `PARAS_CLIENT_TLS_ONLY=YES`
  (no plain fallback). docs/SPVA.md section 2b.
- `Channel::security()` (`ChannelSecurity`: TLS, method, server subject,
  certificate ID and status) and `Context::tlsDescription()`;
  `paras-pvinfo` prints a `Security:` line.
- `Config` fields `pvaTlsKeychain`, `pvaTlsPasswordFile`,
  `pvaTlsNoRevocationCheck`, `pvaTlsOnly`, `pvaTlsStatusWait`.
- `TlsClientContext` and `TlsSocket::connectHandshake` (PVA/Spva): the
  client side of the server's TLS code, same TLS 1.3 profile.
- `make test-spva-client` (tests/spva_client_test.py, 37 checks for each of
  two PKIs; 42 when the Mbed TLS server is built, the board stack).

### Changed
- `Client/ParasClient.h` grew (Config fields, a virtual in `Channel`):
  applications built on the client library are rebuilt against 5.3.0.
  `libParasClient.a`, `paras-client` and `libparas-client` of an SPVA build
  need `-lssl -lcrypto` (an SPVA build's cfg/LINUX.mk lists them).
- The certificate-status monitor reads status PVs over plain pvAccess even
  where `EPICS_PVA_TLS_KEYCHAIN` is set.
- Unusable Secure PVA settings and refused servers are reported once on
  stderr by the client (before, a client never used TLS).

## [5.2.0] - 2026-12-19

### Added
- The `aao` record (array analog output, EPICS base's), with FTVL DOUBLE and
  NELM as a waveform, and its device support: `"Soft Channel"` and
  `"Driver"`. A put to an aao with DTYP `"Driver"` (`OUT "@<driver> <PARAM>"`)
  calls the new `paras::Driver::writeFloat64Array` (Float64Array parameter)
  or `writeInt32Array` (Int32Array, values rounded); by default they keep the
  array. This is the way to give a driver a table, such as a DAC waveform or
  coefficients (docs/HAL.md, sections 3 and 4). New options
  `PARAS_RECORD_AAO`, `PARAS_DEVICE_AAO_SOFT`, `PARAS_DEVICE_AAO_DRIVER`.
- `make test-driver-array` (tests/DriverArrayTest.cpp, 34 checks): tables
  into a driver, refusals and their alarms, read-back over a waveform,
  bumpless start, integer codes, NELM, Soft Channel, links refused at load.

### Changed
- A TOP builds every App's libraries before any program (a `libs` target in
  each App, run first by the TOP's `make` and `make dist`), so an IOC App may
  link drivers from Apps that sort after it (`bz10App` using `dacApp`).
  Existing TOPs get this by copying `templates/top/configure/RULES_APP` and
  `RULES_TOP` from the core.

### Fixed
- An alarm a driver raises on a record (a refused write, or a parameter
  alarm) now clears when the condition ends: the record's message starts
  with the alarm status ("WRITE: GAIN must be 1..64"), which the IOC needs to
  recognise the device's alarm. Before, it stayed on the record until
  another alarm replaced it.
- `make test-makeapp` builds one IOC with the built-in AXI DMA and two
  generated drivers, one from an App that sorts after the IOC's (57 checks).

## [5.1.1] - 2026-12-19

### Fixed
- An App can link a library that another App of the same TOP builds, such
  as a driver made with `makeApp.py -t driver`, so one IOC can run built-in
  drivers and new ones together. In `<prod>_LIBS` every name not starting
  `paras-` is now a library of the TOP (`$(TOP)/lib/<target>`) and is linked
  before the core libraries; before, only the App's own `LIBRARY` entries
  were, and a library of another App failed to link (docs/APPS.md, "An App
  with a hardware driver"). A TOP made with an earlier PARAS gets this by
  copying `templates/top/configure/RULES_APP` from the core.
- `make test-makeapp` now also builds and runs one IOC with the built-in AXI
  DMA driver and a generated driver from another App (54 checks).

## [5.1.0] - 2026-12-19

### Added
- `makeApp.py -t driver NAME [TOP]`: an App built around a hardware driver
  (`paras::Driver`, records with DTYP `"Driver"`), ready to adapt
  (docs/APPS.md, "An App with a hardware driver"). It holds the driver
  (register map, board keys, interrupt handler, acquisition task at the
  Acquisition priority, checked writes, a timeout alarm, polling when the
  board file has no interrupt), a sim model of the device for the HAL sim
  backend, the IOC, a driver test run by `make test`, the records, and
  `iocBoot/iocNAME/` with `board.hal` for the board, `nohw.hal` for a PC and
  an `env` file so the image uses the board file. The same sources build for
  Linux and for the board targets. Names PARAS uses as namespaces are
  refused.
- `make test-makeapp` (tests/makeapp_test.py, part of `make test` on Linux):
  every `makeApp.py` type generated, built against the tree and run; for a
  driver also its own test and its IOC on the sim model over PVA.

## [5.0.8] - 2026-12-17

### Added
- TRNG diagnostics in the IOC shell of board images built with
  `ZYNQMP_ENTROPY=trng`: `trngReg <offset> [value]` reads or writes one
  register of the PL TRNG core (offsets 0x0 to 0xFC), and `trngSample [count]
  [gap_us]` reads raw words at a chosen gap, prints each with its time and
  reports how often the value changes, which gives the time the core needs
  per word (docs/SPVA.md, "When the source is stuck").

### Changed
- The stuck-source message now prints the repeated value and names the
  commands to examine it.
- `entropyShow` keeps working after the source failed its stuck check, for
  diagnosis, and says that TLS stays stopped until the board restarts.

## [5.0.7] - 2026-12-16

### Added
- Regression tests `make test-timesync` (tests/TimeSyncTest.cpp, 42 checks:
  the SNTP client against a fake NTP server in the test: normal and 5 s
  ahead answers, kiss-o'-death, leap 3, stratum 16, forged origin, client
  mode, version 2, no transmit time, short datagram, silent server, NTP era 1
  (2040), address errors, formatUtc, start-up from the environment including
  failure and recovery through the update task, ntpShow and ntpSync) and
  `make test-entropy-show` (tests/EntropyShowTest.cpp, 17 checks: the
  measurements on good, too-fast, shift-register, stuck and biased sources,
  and the entropyShow command). Both are part of `make test` on Linux.

### Changed
- Coverage gates raised to the new measurement: `COVERAGE_MIN_LINE` 69 → 83
  and `COVERAGE_MIN_BRANCH` 47 → 66. With every test running, `make
  coverage` (CA + PVA + Secure PVA) measures 85.0 % of lines, 68.9 % of
  branches and 93.0 % of functions over 188 files, from 70 test programs.

### Fixed
- ntpShow after a second start of the SNTP client (in one process) still
  reported the first start's result ("the operating system keeps this
  clock"); each start now resets the client's state.
- `make test-sim` failed in every fresh checkout: the fixture
  `Sim/tests/data/opal_real/engine_mpi_exit.log` matched the `*.log` ignore
  rule and was never committed. It is now in the repository (Open MPI's
  abnormal-exit message), with an exception in `.gitignore`.
- `make install` of a coverage build wrote a `paras-framework.pc` without
  `--coverage`, so applications built against it (and `make
  test-framework` under `make coverage`) failed to link (`__gcov_init`).
- Coverage of the stream device support (DevStream, StreamPort) and of
  `paras-danfysik-sim` was reported near 0 %: `make test-stream` killed both
  processes, so gcov never wrote their counts. The test now ends the IOC
  with `exit` and the simulator with SIGTERM, which it now handles.
- `make coverage` with Secure PVA: the test programs were linked without
  OpenSSL, and the shared libraries failed to link without `-fPIC`; both stop
  the test run part way.

## [5.0.6] - 2026-12-16

### Added
- PL TRNG register layout as build settings: `ZYNQMP_TRNG_DATA` (data
  offset, default 0x4), `ZYNQMP_TRNG_READY` (ready-bit offset or `none`,
  default 0x0), `ZYNQMP_TRNG_ENABLE=<offset>:<value>` (written once before
  the first read, then 1 ms to settle) and `ZYNQMP_TRNG_GAP_US` (minimum time
  between reads, for cores without a ready flag). The defaults keep the
  earlier layout. Base build (`config/freertos_zynqmp.mk`) and TOPs
  (`templates/top/configure/RULES_APP`, `CONFIG_SITE`); a TOP rebuilds the
  entropy object when these change.
- `entropyShow [words]` (IOC shell): reads raw words from the board's TLS
  entropy source through the same code path and prints the ones fraction
  (overall, worst bit), repeated words, lag-1 bit agreement, byte chi-square
  and read rate (`Framework/ParasEntropyShow.{h,cpp}`); on Linux and RTEMS it
  says the OS provides randomness.
- `paras_entropy.c`: `paras_entropy_source()` (a description) and
  `paras_entropy_raw()` (raw words); builds on a host for its unit test.

### Upgrading TOPs
- A TOP made before 5.0.6 needs the new `configure/RULES_APP` for the TRNG
  layout settings: copy `templates/top/configure/RULES_APP` into it.

## [5.0.5] - 2026-12-16

### Added
- SNTP client for targets where the IOC owns its clock (FreeRTOS boards and
  QEMU, uC/OS-III): `EPICS_TS_NTP_INET=<address>[:port]` (an NTP server such
  as chrony). `iocInit` sets the clock from it before the servers and TLS
  start (waiting up to `PARAS_NTP_WAIT` s, default 10), and an `NTPSync` task
  keeps it in step every `PARAS_NTP_PERIOD` s (default 64). Replies are
  checked (source, mode, nonce, leap indicator, stratum; kiss-o'-death
  reported). Shell commands `ntpShow` and `ntpSync [address[:port]]`. On
  Linux and RTEMS the client only queries: the OS owns the clock.
  `Framework/ParasTimeSync.{h,cpp}`, `docs/TIMESTAMP.md`.
- OSAL: `IUdpSocket::setReceiveTimeoutMilliseconds()` (Linux, FreeRTOS;
  returns false on platforms without one).

### Changed
- The TLS error for an unset clock names the ways to set it
  (RTC, `EPICS_TS_NTP_INET`, `timeSet` before `iocInit`).

## [5.0.4] - 2026-12-16

### Added
- Building Apps from an installed PARAS, as EPICS base's `INSTALL_LOCATION`:
  `make install-base INSTALL_LOCATION=<dir> [INSTALL_STRIP=YES]` copies every
  built target (`lib/<target>`, `include/`, `cfg/<target>.mk`, `bin/LINUX`,
  `dbd/`), `tools/makeApp.py`, `tools/check_licenses.py`, the TOP templates,
  what App TOPs read from PARAS (`tools/pva_client.py`,
  `tests/spva/make_test_pki.py`, the ParasQt App `.ini` configurations) and,
  for ZynqMP targets, the entropy source; `INSTALLED` lists the version and
  targets. Only the current shared-library versions are copied.
- TOP templates: `PARAS_BASE_BUILD` is now chosen by default from what
  `configure/RELEASE` names: a PARAS source tree is built (`YES`, as before);
  an installed PARAS is only linked against (`NO`), with a clear error for a
  target it does not have. `PARAS_BASE_BUILD=NO` also links against an already
  built source tree without compiling it; `YES` on an installed PARAS is refused.
  The build says which: `PARAS base <dir> for <target>: libraries only`.

### Changed
- `cfg/<target>.mk` is relocatable: paths inside base are written as
  `$(PARAS)/...`; ZynqMP targets read the platform (compiler prefix, CPU flags,
  include paths, libraries, linker script) when the App builds, from
  `$(PARAS_THIRDPARTY)/zynqmp/build-<board>/paras-platform.mk`, falling back to
  the platform base was built with.

## [5.0.3] - 2026-12-14

### Added
- Start-up command `halLoadBoard FILE`: loads the board file (docs/HAL.md:
  devices and drivers for `DTYP "Driver"` records) from `st.cmd`. Before
  5.0.3 an IOC started from a script could not load one (`-b` is refused with
  a script), so the `board.hal` packed into an App image went unused.
  Every `iocBoot/<ioc dir>/*.hal` now goes into the image.
- `envPaths` sets `IOCBOOT` (the iocBoot folder; `/paras` on an image, `.` in
  `make dist`): `halLoadBoard("$(IOCBOOT)/board.hal")` works on the host and
  on the board alike.
- App TOP board images: the Vivado design in BOOT.BIN from the TOP:
  `ZYNQMP_BIT`, `ZYNQMP_FSBL`, `ZYNQMP_PMUFW` in configure/CONFIG_SITE (or
  `<ioc>_BIT` ... in the App Makefile), paths relative to the TOP, `none` to
  leave one out; default the board's files in paras-thirdparty (needs
  paras-thirdparty 1.0.1). BOOT.BIN is rebuilt when they change.
- examples/hal/bz10v2-axidma: the App TOP flow (axidma.db, board.hal and
  design_2_wrapper.bit in an IOC TOP).

## [5.0.2] - 2026-12-14

### Fixed
- Board images (App TOP, `TARGET=FREERTOS_ZYNQMP_*`) did not link:
  `undefined reference to 'chdir'`. `Framework/ParasStartup.cpp` tested
  `OSAL_TARGET_OS == OSAL_OS_LINUX` without including `OSALConfig.h`, so both
  names were undefined (0 == 0) and every OS took the Linux branch. It now
  includes `OSALConfig.h` and stops with `#error` if `OSAL_TARGET_OS` is not
  defined. On images, start-up scripts come from the ROM file system and
  `cd` is refused, as 5.0.0 intended.

## [5.0.1] - 2026-12-14

### Fixed
- Board targets (`TARGET=FREERTOS_ZYNQMP_*` from an App TOP): base's
  `libparas-client` did not compile with newlib under `-std=c++11`
  (`strnlen` in `Client/ClientCA.cpp` is POSIX, hidden in strict mode). The CA
  client now bounds the ERROR text itself.
- The client asked the OS for the host name with `gethostname()` directly
  (not OSAL, and missing on FreeRTOS+TCP and Zephyr). New
  `pva::osal::hostName()` (OSALSocket.h): `gethostname()` on Linux, RTEMS and
  the uC/OS-III simulator; `$EPICS_HOSTNAME` (e.g. in the image's
  `/paras/env`), else `paras-freertos` / `paras-zephyr`, on FreeRTOS and Zephyr.

## [5.0.0] - 2026-12-14

PARAS is built and distributed under the PARAS licence only: the tree holds
no third-party or GPL code any more, and it no longer refers to where
third-party code lives. Builds run **from the App folder**: an App TOP's
`configure/RELEASE` names PARAS base and paras-thirdparty, and `make` there
builds the platform (for a board), base for the target, the Apps and, for a
board, the IOC image and BOOT.BIN. MAJOR, because files, build options and
the ZynqMP build steps moved (see Removed; docs/THIRD_PARTY.md, docs/APPS.md
"Board targets", docs/FREERTOS_ZYNQMP_GUIDE.md).

### Removed (moved to separate packages)
- To **paras-thirdparty** (new package): the FreeRTOS ZynqMP platform build
  (`tools/freertos-zynqmp`: CMake, board BSP descriptions, `port/` glue,
  `app/smoke_main.c`, the fetch, FSBL, BOOT.BIN and QEMU scripts), the Zephyr
  BZ10V2 boards (`tools/zephyr-zynqmp`), the board vendor boot files, the
  FreeRTOS+TCP patch, the embeddedsw-derived GEM handler,
  `THIRD_PARTY_NOTICES.md`, `licenses/`, and the EPICS reference
  `docs/reference/6. Database Definition.pdf`. Downloads (embeddedsw,
  FreeRTOS+TCP, Mbed TLS, bootgen) go to `paras-thirdparty/src` instead of
  `tools/freertos-zynqmp/third_party` and `third_party/mbedtls`.
- `make ... zynqmp-platform` (now `make -C <paras-thirdparty> platform BOARD=...`,
  run by the App TOP when needed).
- To **paras-tutorials** (new TOP): `Demo/IrqTutorial` and `Demo/DmaTutorial`
  with their GPL-2.0 kernel modules, now `IrqTutorialApp` and
  `DmaTutorialApp`. The build options `PARAS_RECORD_IRQIN`,
  `PARAS_DEVICE_IRQIN_KERNEL` and `PARAS_DEVICE_NDARRAY_DMA_KERNEL` are gone:
  the Apps' support modules add the record type and the device supports.
- `make dist PARAS_DIST_VENDOR=no` (there are no vendor files to leave out).

### Added
- **App-driven builds** (templates, `tools/makeApp.py`): `configure/RELEASE`
  has `PARAS` and `PARAS_THIRDPARTY` (`makeApp.py --thirdparty`, default the
  paras-thirdparty next to PARAS if there is one). `make` in a TOP runs
  `paras-base` first: the platform in paras-thirdparty if missing, then
  `make -C $(PARAS) ... libs` (and `bins` on Linux) for the target (`PARAS_BASE_CONFIG`,
  `PARAS_BASE_OPTIONS`; empty config: base as already built;
  `PARAS_BASE_BUILD=NO`: never build it). `TARGET=` (was `OS=`, which still
  works) and `TARGETS=` for several in one `make`.
- **Board targets** `FREERTOS_ZYNQMP` (QEMU), `FREERTOS_ZYNQMP_BZ10V2`,
  `FREERTOS_ZYNQMP_ZCU216`: each `PROD_IOC` becomes an image
  `bin/<target>/<ioc>` with `iocBoot/<ioc dir>/st.cmd` (its `< envPaths` read
  as `/paras/envPaths`), `db/`, `dbd/`, `env`, `board.hal` and the TLS identity
  (`id/` or `id.pem`, refused when encrypted) as `/paras`; Secure PVA entropy
  from `ZYNQMP_ENTROPY`/`ZYNQMP_TRNG_BASE`. On a real board also
  `bin/<target>/<ioc>.boot/BOOT.BIN` with `notices/`. `make run-qemu IOC=`.
- Base per target: `lib/<target>`, `include/os/<target>` and `cfg/<target>.mk`,
  where the target is `FREERTOS_ZYNQMP[_<BOARD>]` for ZynqMP. The cfg file
  adds `PARAS_CORE_TARGET`, `PARAS_CORE_OS` and, for ZynqMP, the cross tools,
  CPU flags, platform includes and image link flags/libraries.
- `lib/<target>/libparas-start.a` (ZynqMP): `main()` for App images
  (`OSAL/FreeRTOS/zynqmp/paras_start.cpp` with `PARAS_START_APP_IOC`): network
  up, clock from the RTC, `/paras/env`, TLS identity, then the App's main
  (`paras_app_main`) with `/paras/st.cmd` in a task of its own.
- Start-up scripts on images (`PARAS_STARTUP_ROMFS`): `st.cmd`, `<` and
  `epicsEnvSet` read from the ROM file system; `cd` is refused there.
- `OSAL/FreeRTOS/zynqmp/`: `paras_start.cpp`, `paras_test_start.cpp`,
  `paras_entropy.c`, `paras_fault.c` (PARAS code, stays in base).
- Support modules can add record types: `ModuleRegistrar::recordType(name,
  create, support)` (ParasModule.h, docs/APPS.md "Record types in an App").
- docs/THIRD_PARTY.md: what is where, what needs paras-thirdparty, how to give
  PARAS, the packages and images to others.

### Changed
- FreeRTOS ZynqMP in base needs `ZYNQMP_PLATFORM=<paras-thirdparty>/zynqmp/build-*`
  (no default) and `ZYNQMP_BSP` must match its board; Mbed TLS comes from
  that platform's `ZYNQMP_MBEDTLS_DIR`, on other OSes from `MBEDTLS_DIR`
  (the App TOP passes it). Base no longer looks for `PARAS_THIRDPARTY`.
- `zynqmp-notices` / `zynqmp-bootbin` (base's demos): run paras-thirdparty's
  `make notices` / `make bootbin`.
- `make check-licenses`: the PARAS tree must be all `LicenseRef-PARAS` (any
  other licence and any github.com download in a script is refused);
  `--top` for application TOPs; `--thirdparty` for paras-thirdparty.
- `make install`: `share/doc/paras` has `LICENSE` and `COPYRIGHT`.
- Template `RULES_TOP` (`make dist` of a TOP): the core's licence in
  `notices/paras/`, paras-thirdparty's notices in `notices/thirdparty/` when
  `configure/RELEASE` names it. `.gitignore` template ignores `iocBoot/*/id/`
  and `iocBoot/*/id.pem`.
- ParasQt: the licence dialog has PARAS's licence built in and reads the
  third-party notices and Qt's licence texts at run time (`$PARAS_THIRDPARTY`,
  `notices/` next to the program, `../share/doc/paras-thirdparty`, or
  `qmake PARAS_THIRDPARTY=...` at build time).
- CI (FreeRTOS ZynqMP): builds the platform in paras-thirdparty, base with
  `ZYNQMP_PLATFORM`, and an App TOP image from the App folder (PVA GET in QEMU).

## [4.22.0] - 2026-12-14

### Added
- Licence of every file: each PARAS source file starts with an
  `SPDX-License-Identifier:` line. PARAS's own code is `LicenseRef-PARAS`;
  `xemacps_intr_paras.c` (changed copy of the embeddedsw GEM handler) is MIT
  with Xilinx/AMD's copyright; the tutorial kernel modules stay GPL-2.0.
- `make check-licenses` (`tools/check_licenses.py`): an SPDX line in every
  source file (`--fix` adds `LicenseRef-PARAS`, keeping CRLF files CRLF), a
  licence text in `licenses/` for every other identifier, every downloaded
  repository named in `THIRD_PARTY_NOTICES.md`, no GPL-only Qt module in
  ParasQt, templates with the `_LICENSE_` placeholder; `--top` for
  application TOPs. Run by `check-configs` and `make dist`; `make test-licenses`
  (in `make test`) tests the checker.
- `THIRD_PARTY_NOTICES.md`: FatFs (linked into the FSBL, so part of every
  `BOOT.BIN`) with `licenses/FatFs-ChaN.txt`; the lwIP, libmetal and `xvidc`
  headers of the vendor FSBL BSPs (`licenses/BSD-3-Clause-lwIP.txt`); the
  FreeRTOS+TCP patches (MIT); section 11, the licence of each PARAS file.
- `make install` puts `LICENSE`, `COPYRIGHT`, `THIRD_PARTY_NOTICES.md` and
  `licenses/` into `<prefix>/share/doc/paras/` (`uninstall` removes them).
- `makeApp.py --license <SPDX id>` (default `LicenseRef-PARAS`): the licence
  line of the files it writes; a new TOP gets the core's `LICENSE` and
  `COPYRIGHT`. Templates: `RULES_TOP` has `check-licenses`; `make dist` runs it
  and puts the TOP's licence files and the core's notices (`notices/paras/`)
  into the archive.
- ParasQt: a click on the PARAS badge opens the licence dialog
  (`ParasBranding::showLicences()`: PARAS licence, third-party notices, Qt's
  LGPL-3.0 with the Qt version in use, About Qt); TIFRLinac and LEHIPA also
  have it in their menus. The texts are built into `libParasQtCore`.
  README section "Licences": what giving a ParasQt program to others needs.
- `make ... zynqmp-notices` works without a built platform.

### Fixed
- `make test-menuconfig` (part of `make test` on Linux) failed since 4.20.0:
  menuconfig could not read the backend-dependent
  `PARAS_PROTO_SPVA_REQUIRES`. It is now plain `:=` plus `+=` for OpenSSL,
  and menuconfig reads `+=` lines.

## [4.21.1] - 2026-12-14

### Added
- `THIRD_PARTY_NOTICES.md` and `licenses/`: every third-party component PARAS
  uses, where it ends up (board image, Linux, ParasQt, build tools only), its
  licence and what giving it to others requires; full licence texts (Mbed TLS
  dual licence, Apache-2.0, MIT for FreeRTOS and Xilinx embeddedsw, LGPL-3.0,
  GPL-3.0, GPL-2.0). Mbed TLS is used under Apache-2.0.
- `zynqmp-bootbin` (and `make ... zynqmp-notices`) writes `notices/` next to
  `BOOT.BIN`: the notices, `LICENSE`, `COPYRIGHT`, `licenses/` and newlib's
  licence files from the toolchain.
- `make dist PARAS_DIST_VENDOR=no`: source tarball without the board vendor
  files (`tools/freertos-zynqmp/vendor`, bitstream and FSBL BSP), for giving
  PARAS outside the projects that own the boards.

### Fixed
- ZynqMP: the ROM file system was not rebuilt when only the settings changed:
  adding `ZYNQMP_ROOTFS_ID` (or changing `_ENV`, `_DB`, `_MACROS`, `_BOARD`) to
  an existing build kept the old `rootfs.tar`, so `BOOT.BIN` had no TLS
  identity. The settings are now kept in `rootfs.inputs` and a change rebuilds
  it. The same for `ZYNQMP_ENTROPY` (`paras_entropy.o`) and for the Mbed TLS
  CPU flags and `MBEDTLS_DIR` (`mbedtls/build.inputs`).
- `LICENSE`: "Government of INDIA", "Union Territories" (typos).

## [4.21.0] - 2026-12-13

### Added
- `makeApp.py -t app NAME [TOP]` (as EPICS `makeBaseApp.pl -t example`): an
  App with its own support library and the IOC using it. `src/` has device
  support for ai/ao/bi/bo (DTYP "NAME", a simulated device class to replace
  with the real I/O), the module registration and `NAMESupport.dbd`;
  `Db/NAME.db`; `make` installs `lib/<OS>/libNAMESupport.a`,
  `dbd/NAMESupport.dbd`, `db/NAME.db` and `bin/<OS>/NAME`; `iocBoot/iocNAME/st.cmd`
  loads the .dbd and the database. docs/APPS.md.

## [4.20.5] - 2026-12-13

### Fixed
- FreeRTOS: TCP sockets report the peer's address (`FreeRTOS_GetRemoteAddress`),
  so SPVA audit lines read "from 10.0.3.2" instead of "from ?".

## [4.20.4] - 2026-12-13

### Fixed
- FreeRTOS ZynqMP link: "undefined reference to `_gettimeofday'". Mbed TLS
  started `mbedtls_time` at the C library's time(), which on bare-metal
  newlib needs a syscall the boards do not have. Its default is now PARAS's
  clock (`MBEDTLS_PLATFORM_STD_TIME paras_mbedtls_time`). Checked with an
  aarch64 cross-compile of the whole Mbed TLS library: no other OS calls.

## [4.20.3] - 2026-12-12

### Fixed
- FreeRTOS ZynqMP build: `paras_start.cpp` did not compile ("'setenv' was
  not declared"): newlib hides setenv() under -std=c++11; declared there.
  `MbedPlatform.cpp` no longer uses std::to_string (same newlib reason).

## [4.20.2] - 2026-12-12

### Fixed
- Mbed TLS build: clients with **RSA keys** (all PVACMS certificates) were
  refused with "SSL - The handshake negotiation failed". Mbed TLS 3.6 needs
  `MBEDTLS_X509_RSASSA_PSS_SUPPORT` to check an RSA-PSS CertificateVerify;
  now on. The signature-algorithm list also names rsa_pkcs1_sha256/384/512
  for certificate signatures (PVACMS signs sha256WithRSAEncryption); without
  them OpenSSL clients with such a chain sent no certificate.
- Mbed TLS build: certificate IDs of certificates with 160-bit serials
  (OpenSSL's default) were empty.

### Added
- `make test-spva` (Mbed TLS) also runs with RSA-2048 keys and RSA-signed
  certificates (`PARAS_SPVA_KEY=rsa` in `make_test_pki.py`), like PVACMS.
- `make PARAS_MBEDTLS_DEBUG=y` + `PARAS_MBEDTLS_DEBUG=<1..4>` at run time:
  Mbed TLS handshake trace on stderr (diagnosis builds).

## [4.20.1] - 2026-12-12

### Changed
- FreeRTOS ZynqMP: Mbed TLS is built with the Cortex-A53's Arm v8
  cryptography extension (`ZYNQMP_CRYPTO_EXT=y`, default): AES rounds, the
  GCM multiply (PMULL) and SHA-256 in hardware instructions. Xilinx WP512
  measured AES-GCM-256 on the A53 at ~8 MB/s in plain C and ~300/180 MB/s
  (encrypt/decrypt) with the extension; 4.20.0 used plain C. The CSU AES
  engine is not used (see docs/SPVA.md).

## [4.20.0] - 2026-12-12

### Added
- **Secure PVA on the boards: Mbed TLS backend** (`PARAS_TLS_BACKEND=mbedtls`,
  the default on an RTOS; Mbed TLS 3.6.8 from `MBEDTLS_DIR`). The same SPVA
  server code, TLS 1.3 profile, logs and environment as the OpenSSL build;
  `PVA/Spva/Tls/` holds the configuration (`paras_mbedtls_config.h`: TLS 1.3
  server only, AES-GCM/ChaCha20, X25519/P-256/P-384, ECDSA/RSA-PSS), the
  platform glue (entropy hook `paras_spva_entropy()`, OSAL clock, one lock)
  and `TlsContext`/`TlsSocket` for Mbed TLS. Identity in PEM (a folder with
  `key.pem`/`cert.pem`/`ca.pem`, or one `.pem` file). No certificate status in
  this build (logged); `PARAS_SPVA_STATUS` gates the monitor in `PVAUDP`.
- FreeRTOS ZynqMP: `ZYNQMP_ROOTFS_ID` links the TLS identity into the image
  (`/paras/id`, set as `EPICS_PVAS_TLS_KEYCHAIN` by `paras_start.cpp`);
  `ZYNQMP_ENTROPY` = `jitter-test` (QEMU default, warns) / `trng`
  (`ZYNQMP_TRNG_BASE`) / `adc` / `none` (`port/paras_entropy.c`);
  `ZYNQMP_ROOTFS_ENV` puts `NAME=VALUE` settings in the image (`/paras/env`);
  `fetch-deps.sh` fetches Mbed TLS; `run-qemu.sh` forwards the TLS port
  (`HOST_SPVA_TCP`, `GUEST_SPVA_TCP`).
- `make PARAS_TLS_BACKEND=mbedtls test-spva` on Linux (build/LINUX_MBEDTLS):
  `spva_test.py` with PEM identities (`PARAS_SPVA_BACKEND=mbedtls`), 66 checks.
  `PARAS_SPVA_LOG_DIR` keeps each test server's output.

### Changed
- `PARAS_PROTO_SPVA` is no longer Linux only; with OpenSSL it still is, and
  only the OpenSSL backend needs `PARAS_CLIENT`.

## [4.19.0] - 2026-12-10

### Changed
- **The data archiver is its own project** (`paras-archiver` TOP,
  `ArchiverApp`), like the gateway. It took with it `Archiver/`, `tools/masar`,
  `tools/paras_archiver_healthcheck.py`, `tools/paras_waveform_inspect.py`, the
  archiver and DBLayer tests, the stand-in headers and `docs/ARCHIVER.md`. The
  monitor-queue tests (`WaveformLoadGenerator`, `MonitorOverrunProbe`) stay in
  the core.
- `IOC/Json` moved to `libparas-core`, for client-only applications.
- `bin/<OS>` also has `CAPVAServerDemo` and `PVAServerDemo`, and
  `dbd/parasSupport.dbd` is installed, for applications' tests.
- TOP template `RULES_APP`:
  - `LIBRARY` (static libraries in `$(TOP)/lib/<OS>`)
  - `TESTPROD` (test programs; sources may be outside `src/`)
  - `TEST_TARGETS`
  - `make dist` names the archive after the project, without a version in
    the folder name.
- ParasQt MasarViewer: the archive client comes from paras-archiver
  (`qmake PARAS_ARCHIVER=...`, default: next to the core).
- Libraries' soname 4.19: applications relink once (`make clean && make`).

## [4.18.0] - 2026-12-10

### Added
- **Applications outside the core, EPICS style** (docs/APPS.md):
  - The core builds three libraries in `lib/<OS>`: `libparas-core` (OSAL,
    codec, CA wire, SPVA TLS parts), `libparas-client` (client, certificate
    status) and `libparas-server` (IOC, PVA/SPVA/CA servers, `paras::Ioc`);
    shared (`.so`, soname MAJOR.MINOR, `$ORIGIN` between them) and static
    (`.a`) on Linux, static on RTOS targets. Shared code exists once, so an
    application may link server and client. Linux objects are now built with
    `-fPIC` (`make clean` once after updating).
  - `include/paras/`, `include/os/<OS>/paras_config.h`, `cfg/<OS>.mk` (flags
    for applications) and `bin/<OS>/` (paras-ioc, client tools).
  - TOP templates (`templates/top`, `templates/ioc`) and `tools/makeApp.py`:
    `configure/RELEASE` points at the core, `RULES_APP`/`RULES_TOP` build
    `xxxApp` programs against the shared libraries, `make dist` links them
    statically into `dist/<TOP>-<version>-<OS>.tar.gz` with `iocBoot`.
  - **Start-up scripts:** `prog st.cmd` (`paras::iocMain`, Linux and RTEMS) with
    `epicsEnvSet`, `epicsEnvShow`, `cd`, `<`, `dbLoadDatabase`,
    `dbLoadRecords`, `iocInit` and IOC shell commands after it; iocsh syntax
    and `$(NAME=default)` expansion. `make test-startup-parse` (24 checks).
- **The PARAS gateway is its own project** (`paras-gateway` TOP, GatewayApp),
  built on these libraries; it is not part of the core. `config/gateway.config`
  is the core preset for a gateway host (PVA, SPVA, CA, client).
- Tests: the SPVA test ports moved below the Linux ephemeral port range
  (`PARAS_SPVA_PORT_BASE` 21100, `PARAS_SPVA_STATUS_PORT_BASE` 21300), so a
  client connection can no longer hold a test server's port under `make -j test`.
- **Secure PVA, phase 1: the SPVA server** (`PARAS_PROTO_SPVA`, Linux,
  OpenSSL; default off; docs/SPVA.md), after the SPVA protocol
  specification (wire version 2, PVXS 1.4.1):
  - TLS 1.3 listener next to plain PVA (`EPICS_PVAS_TLS_PORT`, 5076) when
    `EPICS_PVAS_TLS_KEYCHAIN` names a PKCS#12 keychain; the PVXS variables
    (`_KEYCHAIN_PWD_FILE`, `_OPTIONS` `client_cert=require|optional`
    `no_revocation_check`, `_STOP_IF_NO_CERT`, `EPICS_PVA_TLS_*` fallback).
  - SPVA TLS profile: TLS 1.3 only, the specified cipher suites, groups and
    signature algorithms, no tickets/resumption/0-RTT/SNI; client
    certificates path-validated strictly against the keychain's CA
    certificates, `clientAuth` required; client certificate required by
    default.
  - `PVA/Spva/TlsSocket`: TLS over any OSAL TCP socket with memory BIOs (no
    OS calls), safe for the receive thread and the monitor sender together,
    keeps the receive timeout (echo) semantics; 64 kB write pieces.
  - UDP and TCP searches asking for `tls` answered with the TLS port.
  - Connection validation offers `x509` (last in the list, where PVXS
    clients look for the preferred method) on TLS connections with a
    verified certificate; the client's method, account (CN), authority
    chain, address and TLS flag are kept per connection
    (`PVAConnection::peerCredentials()`) and logged for audit.
  - OSAL: `ITcpSocket::peerAddress()` (Linux implemented).
- **Secure PVA, phase 2: certificate status** (spec 7, 8.4, 15.2):
  - Certificates with a status PV (PVACMS `CERT:STATUS:<issuer>:<serial>`),
    the server's own and each client's, are watched with the PARAS pvAccess
    client (`PVA/Spva/CertStatusMonitor`), one monitor per certificate
    shared by its connections; `PARAS_PROTO_SPVA` now needs `PARAS_CLIENT`.
  - GOOD only for VALID confirmed by the update's signed OCSP response
    (issuer or delegated responder, chained to the keychain's CA, naming
    this certificate, current); REVOKED/EXPIRED/notAfter close; everything
    else (PENDING, PENDING_APPROVAL, PENDING_RENEWAL, unsigned or stale) is
    UNKNOWN; GOOD expires at the OCSP nextUpdate without a fresh update.
  - Own certificate: TLS offered (searches, accept) only while GOOD; BAD
    switches TLS off until restart and closes TLS sessions.
  - Clients: admitted when GOOD; a first status that is not GOOD drops the
    connection (give-up rule); later UNKNOWN pauses the session (requests
    held in order, ECHO answered, monitor updates held), GOOD resumes it,
    BAD closes it. `PARAS_SPVA_ADMISSION_WAIT_MS` (default 20 s) bounds the
    wait for a first status.
  - Phase 1's refusal of certificates with a status PV is gone;
    `no_revocation_check` now means "use them unwatched".
  - Tests: `make test-cert-status` (classification, MC/DC) and
    `tests/spva_status_test.py` (49 checks) against `tests/spva/FakePvacms`,
    a PARAS-served stand-in for PVACMS with test-CA-signed OCSP responses.
  - Tests: `make test-spva-config` (environment, MC/DC) and `make test-spva`
    (65 checks with Python TLS 1.3 clients and a generated test PKI:
    `tests/spva/make_test_pki.py`).

## [4.17.0] - 2026-12-08

### Added
- **LLRF clock driver for the ZCU216 + CLK104** (`PARAS_DRIVER_LLRF`, on by
  default; design doc "Universal RFSoC LLRF - Clock Plan and Driver Design"):
  - HAL: `hal::I2cBus` (`Board::i2c()`, board key `i2c = <controller>`),
    polled Cadence PS I2C on ZynqMP, device models on sim.
  - `Driver/Clk104.*`: bus switch (0x74), SC18IS602 I2C-to-SPI bridge
    (0x2F), LMK04828 and LMX2594 chip drivers with lock read-back through
    the AXI GPIO SDO mux, and the card layer (`clk104::Board`), following
    the working bench program.
  - `Driver/LlrfClock.*`: driver `llrf-clock`, state machine
    OFF -> PROGRAM -> LOCK -> TILES -> MTS -> NCO_SYNC -> READY / FAULT.
    Plans from `llrf_plans.h` (bench, rf150, rf325, rf650), clock source
    INTERNAL or EXT_REF_CLEAN (RF into the LMK CLKin; PLL1 dividers worked
    out for the reference), re-plan at runtime only in MODE OFF, lock
    watched in READY (loss of lock: FAULT, MAJOR alarm, tiles shut down).
    EXT_REF_DIST and EXT_SAMPLE_CLK are refused on a stock CLK104.
  - RF tiles through an `RfdcControl` interface: a sim backend now; on the
    board the driver runs clocks only until the RFDC backend exists.
  - `Driver/Clk104Sim.*`: sim model `clk104` of the whole card (PLL lock
    from the programmed dividers, output and SYSREF frequencies).
  - Example `examples/hal/zcu216-llrf-clock/` (board file, sim board file,
    `llrf-clock.db` with the `CAV:LLRF:` names).
  - Tests: `make test-clk104` (each layer on the sim card) and
    `make test-llrf-clock-ioc` (paras-ioc over pvAccess: start, rules,
    re-plan to the RF, refused plan with the wrong reference).
- `tools/llrf-plan`: LLRF clock-plan calculator for the ZCU216 + CLK104.
  Checks harmonic folding, converter limits, one SYSREF below 10 MHz and
  LMK PLL1 lock to the RF reference, and writes the LMK04828/LMX2594 tables
  (`llrf_plans.h`) for the plans that pass, changing only the fields that
  differ from the working bench tables; a self-test reproduces the bench
  tables bit for bit. Stock CLK104: 150, 325 and 650 MHz possible (SYSREF
  8.333 MHz); 352.21 MHz needs the LMK distribution-mode rework.

## [4.16.0] - 2026-12-08

### Added
- **ZCU216 board** (AMD/Xilinx RFSoC ZU49DR, TIFR Linac design) for FreeRTOS
  on the ZynqMP A53: `ZYNQMP_BSP=zcu216`. Board description
  `tools/freertos-zynqmp/bsp/zcu216` (GEM3 with TI DP83867 PHY, UART0,
  99.999001 MHz system counter, 4 GB DDR4, default IP 192.168.1.20 and its
  own MAC so it can share a network with a BZ10V2); boot files in
  `tools/freertos-zynqmp/vendor/zcu216` from the Vitis platform
  `baremetal_09_01_freertos` (FSBL source and pre-built BSP, PMU firmware,
  `design_1_wrapper.bit` with the RF data converter and AXI GPIO);
  `scripts/build.sh` preset; build directory `build/FREERTOS_ZYNQMP_ZCU216`.
- `scripts/build-fsbl.sh` builds FSBLs from classic Vitis platforms
  (`zynqmp_fsbl_bsp/psu_cortexa53_0/{include,lib}`, `lscript.ld`,
  `xfsbl_translation_table.S`, no `Xilinx.spec`) as well as the unified
  (SDT) layout; it links the BSP libraries that are present.
- `scripts/make-bootbin.sh`: per-board PMU firmware default
  (`vendor/<board>/boot.conf`, `PMUFW_DEFAULT=`); the ZCU216 uses its
  `pmufw.elf`, the BZ10V2 still boots without one. `PMUFW=none` overrides.

## [4.15.1] - 2026-12-08

### Fixed
- ZynqMP/FreeRTOS: PVA clients were disconnected every 15-30 s and
  reconnected at once (`<Disconnect>` in pvmonitor, "receive ended ...
  last command 0x02" in the connection log). FreeRTOS_recv() returns 0 when
  the receive timeout expires; the FreeRTOS socket layer passed that on, and
  the PVA server took its 15 s idle timeout for a closed connection and
  dropped any client that had sent nothing for 15 s. The FreeRTOS socket now
  follows the OSAL contract (-1/EAGAIN on timeout, 0 when the peer closed),
  so the server sends its echo probe instead. Linux was not affected.
  (Ported from 4.10.10.)
- PVA echo: a client's own echo is now always answered. Before, an echo that
  arrived while the server's probe was outstanding was taken as the answer
  and left unanswered, which makes pvAccess clients drop the connection.
  Server probes now carry a 4-byte tag, so a mirrored probe is recognised.

## [4.15.0] - 2026-12-06

### Added
- **PVA monitor queue** (`PVA/MonitorOutbox`): a client may ask for up to
  `queueSize` pending updates per monitor with the pvRequest option
  `record[queueSize=N]` (string, int or double), clamped to
  1..`PARAS_PVA_MONITOR_QUEUE_MAX` (default 32, build-time). Updates are
  sent in order, one per monitor in turn. A full queue merges into its
  newest update and sets the **overrun** bits, which are now sent in monitor
  events (they were always empty); `MonitorOutbox::overruns()` counts merges.
  Memory per queued update is one copy of the value (see
  `docs/MONITOR_EVENTS.md` for the BZ10V2 heap budget).
- PARAS client: `MonitorOptions{queueSize}` for `IChannel::monitor`, sent as
  `record._options.queueSize`; `Data::overrun` reports overrun bits.
- Archiver: `default_queue_size` (8) and per-PV `queue_size` ask the IOC for
  a monitor queue; `IOC overruns` in the status line and `ioc_overruns` in
  `--status-file`.
- Tests: `test-monitor-queue` (queue order, full-queue merge with overrun
  bits, lossless drain, stale posts, round robin, forget, clamp);
  `test-monitor-overrun` (over the wire: a slow subscriber gets the overrun
  bit on exactly the events after a merged update, with queues of 1 and 32;
  one that keeps up gets every update); 7 config MC/DC checks for the queue
  keys.

### Changed
- `make test-archiver-load` is strict by default: a waveform merged in the
  IOC fails it (`PARAS_LOAD_STRICT=0` to report only; `PARAS_LOAD_QUEUE`).
  With the queue of 8 the 4 x 4096 x 50 Hz run archives every put.
- Clients that do not ask for a queue get the previous behaviour (one
  pending update), except that overrun bits are now set when it merges.

### Fixed
- Makefile: every dependency file under the build directory is read, so a
  changed header rebuilds the client library and every other object that
  includes it (a new virtual in `Client/ParasClient.h` previously left
  `ClientCA.o` with the old vtable: a crash, not a build error).

## [4.14.0] - 2026-12-06

### Added
- **Full-rate waveform archiving: the `chunks` storage**
  (`Archiver/DBLayer/Chunks/DBChunks.cpp`), after the EPICS Archiver
  Appliance's storage stages. Binary chunk files per PV and time partition
  (hour, day, month, none); waveforms as raw little-endian records in the
  IOC's element type (f32, f64, i16, ...: nothing lost, a float waveform
  takes 4 bytes per point) with a 16-byte index record each (time, count,
  alarm, flags); scalars and other events as archive documents. Crash-safe
  appends (a partial record is cut on reopen), shared/exclusive file locks
  between writer and mover. Config: `stages` [{name, directory, partition,
  retention_days}], `catalog`, `move_grace_seconds`, `fsync`.
- **Stage mover** thread in `paras-archiver` (`IArchiveStore::maintain`):
  appends ended partitions to the next stage (journalled: a crash mid-move is
  undone and redone) and deletes partitions past `retention_days`.
- **Selected runs** (`Archiver/Retrieval/ArchiveRuns.h`): `paras-archive run
  save NAME --start --end (--group | PVs) [--to DIR] [--comment]`, `run
  list`, `run show`; a run is a time window copied at full rate (paged) into
  its own location in the chunk format, with a `run.json` manifest, kept
  after the archive's retention; it is itself a readable archive.
- **`tools/masar/paras_runs.py`**: NumPy reader for runs and chunk stages
  (`Run.waveforms()` gives memory-mapped (N, n) arrays; `read_waveforms()`
  reads any window across stages).
- **MasarViewer** (`tools/ParasQt/Apps/MasarViewer`, C++, Qt 5.15/6): the
  MASAR Viewer on the PARAS archive service: system / config filter,
  snapshot search by description, author and time range, display, search by
  ID, Restore Machine (with Not Restore and PV search filtering, per-PV
  result), Compare Live Machine, Compare Snapshots, Export to CSV/JSON,
  Ramping Machine, PV Search (`*`, `?`, `[m-n]`, `[!set]`, nested).
  `ParasArchiveClient` gains `listConfigs`, filtered `listSnapshots`, and
  `liveValues`. `make check-masar-viewer` compiles them against Qt stand-in
  headers (`tests/qtstub`).
- MASAR configs with `system` and `description` (`masar.groups.NAME:
  {system, description, pvs}`); `listGroups` filters by `system` and
  `pattern` and returns `configs`; `listSnapshots` filters by `comment`,
  `author` (globs) and save time (`start`, `end`). Python: `list_configs()`,
  filtered `list_snapshots()`.
- `paras-archiver --status-file FILE` (JSON every status period); the status
  line shows the stored rate, writer load and stage moves.
- `Sample::elementType`, `db::elementTypeOf()` (from CA `DBF_*` / PVA field
  types), `"etype"` in archive documents.
- Tests: chunk store in `DBLayerTest` (conformance, stages, moves, late data,
  crash and journal recovery, retention, element types); chunks backend,
  runs and the NumPy reader in `test-archive-retrieval`;
  `make test-archiver-load` (4 x 4096 x 50 Hz from an IOC, every waveform
  checked by sequence number; `PARAS_LOAD_SECONDS=600` for 10 minutes;
  `tests/WaveformLoadGenerator.cpp`); config checks for the new keys.
- Example `Archiver/archiver-waveforms-ml.example.json`.

### Changed
- The archiver queues readings as binary `db::Sample`s (`makeSample()`); JSON
  is made only for the spool (and by stores that store JSON).
  `Storage::writeSamples()` added; `makeDocument()` is now
  `encodeDocument(makeSample())`.
- Makefile: dependency files of `build/LINUX/archiver` objects are included,
  so a changed header rebuilds them.

### Measured (2-core build host, IOC, archiver and disk on one machine)
- 4 waveforms x 4096 points x 50 Hz from a PARAS IOC into chunks, 10 minutes:
  120,000 puts; the archiver stored every update it received (dropped 0,
  queue at most 44, writer busy 4.6% average / 8.5% peak, 3.9 GB);
  119,981 waveforms archived: 19 were merged in the IOC before sending (the
  PARAS PVA monitor outbox holds one pending update per monitor) at the 5
  moments the load generator ran late.

### Known limitation
- A PARAS PVA monitor keeps one pending update (`PVA/MonitorOutbox.h`), so
  updates that come faster than they can be sent are merged in the IOC;
  `test-archiver-load` reports them (fatal with `PARAS_LOAD_STRICT=1`).

## [4.13.0] - 2026-12-06

### Added
- **DBLayer** (`Archiver/DBLayer`, `Archiver/DBLayer/README.md`): the
  archiver's database abstraction layer, organised like OSAL: one API
  (`DBLayer.h`: `Sample`, `Snapshot`, `IArchiveStore`, `createStore()`), one
  folder per backend, chosen at build time (`ARCHIVER_DB_POSTGRES`,
  `ARCHIVER_DB_REDIS`, `ARCHIVER_MONGO`) and at run time (`storage.type`).
  Every backend stores every kind of PV: numeric scalars, waveforms, strings,
  string arrays, enums, alarm, ns time stamps, connection events, complete
  pvAccess structures.
  - **PostgreSQL** (`storage.type: "postgresql"`): own protocol-3 client on
    the OSAL socket API (no libpq): SCRAM-SHA-256, md5, password and trust
    logins; one row per event with waveforms as `float8[]`, strings and enums
    as `jsonb`, index `(pv, t_ns)`; `<table>_pvs` and `<table>_snapshots`;
    optional TimescaleDB hypertable (`timescale`). A batch is one
    transaction.
  - **Redis** (`storage.type: "redis"`): own RESP2 client (no hiredis): one
    stream per PV with entry IDs from the EPICS time, so `XRANGE` is a time
    range; waveforms as packed float64 (NaN and infinities kept exactly);
    `AUTH` (user/password) and database select; `MULTI`/`EXEC` per batch.
  - **MongoDB** moved into the DBLayer (`DBLayer/Mongo/DBMongo.cpp`) with the
    same documents and time-series collection as before, plus reading and
    snapshots.
  - **files** backend with reading (scans the daily JSON-lines files).
- Hybrid storage keeps numeric waveforms in HDF5 and sends the rest to any
  DBLayer backend: `storage.metadata` (`mongodb` default, `postgresql`,
  `redis`, `files`). A hybrid archive can be read (`makeHybridReader`: HDF5
  rows merged with the metadata store).
- New storage keys: `password`, `table` (= `collection`), `prefix`,
  `metadata`, `timeout_seconds`, `max_length`, `timescale`; new section
  `masar` (`service`, `groups`).
- **Archive retrieval** (`Archiver/Retrieval`), one API for every backend:
  `listPVs`, `listGroups`, `history`, `valuesAt` (machine state at any
  archived time), `saveSnapshot` / `listSnapshots` / `retrieveSnapshot`
  (MASAR events; snapshots are immutable), `info`.
  - `paras-archive`: the CLI (`--config` reads the database, `--service`
    asks the service): `pvs`, `groups`, `history`, `at`, `snapshot
    save|list|show`, `restore` (writes only with `--yes`; `--dry-run`
    checks), `call`, `migrate --to` (copy an archive, e.g. hybrid HDF5 +
    MongoDB, into PostgreSQL or Redis, with its snapshots). `--json` output.
  - `paras-archive-service`: a PARAS-FRAMEWORK IOC serving the retrieval API
    as one pvAccess RPC channel (default `PARAS:ARCHIVE`), MASAR-style
    `function=` argument; NTTable results, or JSON with `format=json`.
  - Restore (`Restore.h`): archived values written back over CA or PVA with
    completion, per-PV report (written, checked, skipped, failed).
  - `ArchiveRpcClient` and `libParasArchiveClient.a`
    (`make archive-client-lib`) for C++ and Qt tools.
- **MASAR tools** (`tools/masar/README.md`): `paras_masar.py` (Python,
  standard library only; p4p, `paras-pvcall` or `paras-archive` transports;
  restore with p4p or `paras-pvput`/`paras-caput`) and
  `qt/ParasArchiveClient` (QObject for Qt 5.15/6 GUIs, `paras_archive_client.pri`).
- Example configurations `Archiver/archiver-postgresql.example.json`,
  `archiver-redis.example.json`, `archiver-hybrid-postgresql.example.json`.
- Tests: `make test-dblayer` (codec, crypto vectors, URIs, times, and one
  conformance suite on files, PostgreSQL (SCRAM and md5, `schema.table`) and
  Redis, against private servers started by `tests/dblayer_test.py`);
  `make test-archive-retrieval` (IOC, archiver, files/PostgreSQL/Redis, CLI,
  RPC service, Python helper, restore into the IOC, migrate);
  `check-archive-client-lib`; new configuration checks in
  `ArchiverConfigMcdcTest`. Both new tests are part of `make test` with CA+PVA.

### Changed
- `Archiver/MongoStorage.cpp` is replaced by `DBLayer/Mongo/DBMongo.cpp`;
  `makeMongoStorage()`, `makeFileStorage()` and `makeHybridStorage()` keep
  their signatures and behaviour. Configuration parsing moved to
  `Archiver/ArchiverConfig.cpp`. `paras-archiver` chooses its storage with
  `makeStorage()`; `--help` lists the storage types built in.
- `tests/mongostub` and `tests/hdf5stub` declare the additional driver calls
  (find options, insert_one, relaxed JSON; read-only open, link names).

### Notes
- MongoDB reading and the HDF5 reader are compile-checked against the
  stand-in headers only; run `make test-archiver-mongo` and
  `make test-archiver-hdf5` on a host with the driver and HDF5.
- No TLS in the PostgreSQL and Redis clients: use a trusted network or a
  tunnel. Reading an HDF5 file the archiver is writing needs
  `HDF5_USE_FILE_LOCKING=FALSE`; database waveform storage has no such limit.
- The Qt wrapper (`tools/masar/qt`) is not built by the PARAS Makefile; its
  C++ core (`libParasArchiveClient.a`) is.

## [4.12.0] - 2026-12-05

### Added
- Zephyr boards for the BZ10V2 (`tools/zephyr-zynqmp`): `bz10v2` (the board)
  and `bz10v2_qemu` (QEMU `xlnx-zcu102`), on Zephyr's ZynqMP APU SoC. They
  boot like the PARAS FreeRTOS board build: FSBL + vendor bitstream + the
  image on A53-0 at EL3 in `BOOT.BIN`, no TF-A, no PMU firmware. Zephyr
  sets up EL3 and runs at secure EL1, writes the counter frequency (33.333
  MHz board, 62.5 MHz QEMU), and drives GEM3 (board) / GEM0 (QEMU) with its
  `xlnx,gem` driver and the generic IEEE PHY driver (JL2121, KSZ9031); GEM
  descriptor rings in non-cacheable memory. UART0 console, static IPv4
  192.168.1.10 (board) / 10.0.3.15 (QEMU), as the FreeRTOS build.
  `west build -b bz10v2 Demo/PVAServerDemo/zephyr`; the application adds
  `tools/zephyr-zynqmp` to `BOARD_ROOT`.
- `tools/zephyr-zynqmp/scripts/make-bootbin.sh` and `run-qemu.sh`: the
  FreeRTOS scripts with the Zephyr image as default.
- PHY address check at start on boards with a Xilinx GEM: the image scans
  the MDIO bus and prints where a PHY answers next to the devicetree
  address (the FreeRTOS build detects it; Zephyr needs it in the
  devicetree, `BZ10V2_PHY_ADDR`).

### Fixed
- Zephyr `qemu_cortex_a53`: enable the FPU (arm64 code is otherwise built
  for general registers only, which PARAS's floating point does not
  compile with) and give the C library a 64 MiB heap (16 KiB by default
  with an MMU).

### Notes
- Not yet built with a Zephyr tree: see "First build: what to check" in
  `tools/zephyr-zynqmp/README.md`. Needs a Zephyr tree with the ZynqMP APU
  SoC (`main` after 4.4.0).

## [4.11.0] - 2026-12-05

### Added
- Zephyr port, first milestone (`OSAL/Zephyr`, `OSAL_OS_ZEPHYR`): tasks on
  `k_thread` with stacks allocated at run time and freed by a reaper
  thread, `k_mutex`, `k_sem` events (ISR-safe), timer events and a
  calibrated wall clock on the kernel's 64-bit tick/cycle counter, and BSD
  sockets. Because `zsock_shutdown()` has no effect in Zephyr, the socket
  backend waits for data in 50 ms `poll()` slices, so `shutdown()` from
  another task still ends a blocked receive (PVA send failure, CA circuit
  reaping). Receive timeouts keep the `EAGAIN` result PVA relies on.
- Zephyr application `Demo/PVAServerDemo/zephyr` (`west build -b native_sim`
  or `-b qemu_cortex_a53`): the PVAServerDemo IOC with the IOC shell on the
  console UART, database and generated DBD embedded in the image.
  Component selection stays in `config/components.mk`: the Zephyr build
  runs the new `make OS=ZEPHYR zephyr-export`, which writes the selected
  source list, `paras_config.h` and the DBD. PVA only for now
  (`PARAS_PROTO_CA=y` is refused with a message).
- `make test-zephyr-osal` (part of `make test` on Linux): the Zephyr backend
  built against a pthread stand-in for the kernel API
  (`tools/zephyr_host_shim`, test only), running a new Zephyr backend test
  (join, reaping, priorities, cross-task `shutdown()`, receive timeout, UDP
  bound, clock) and the portable OSAL timer, work-queue and `receiveFor`
  tests. No Zephyr toolchain needed.
- `PVAServerDemo::loadDatabaseText()`: load the database from text in memory.

### Changed
- `Shell/Console/FreeRTOSConsole.cpp`: the host stdin default is not built
  for Zephyr (`native_sim` defines `__linux__` too); the Zephyr
  application provides the console hooks.

### Notes
- Not yet built with a real Zephyr tree: see "First build on Zephyr" in
  `OSAL/Zephyr/README_ZEPHYR.md` for what to check.

## [4.10.9] - 2026-12-04

### Added
- PVA server: one console line per closed client connection, with the
  reason, how long it lasted and the last command received, e.g.
  `PVA: [uptime 812 s] connection #41 closed after 28.6 s: receive ended
  (client closed the connection, or TCP reset/error) (last command 0x0D)`.
  Reasons: client closed / TCP reset, send failed (error or 2 s send
  timeout), no reply to echo probes, oversized message, message cut short,
  request handler failed. Used to trace clients' periodic `<Disconnect>`
  on the ZynqMP board. Shown at the default log level (WARN).

## [4.10.8] - 2026-12-04

### Added
- ParasQt: PARAS branding built into `libParasQtCore` (`Core/ParasBranding.*`).
  Every ParasQt application gets the PARAS icon and, on each main window, the
  PARAS badge in the status bar, without calling anything; application code
  cannot replace or remove them. TIFRLinac keeps its toolbar badge (now from
  the library); MultiKeyDemo shows the badge too.
- ZynqMP: `ZYNQMP_TASK_STACK_KB` (default 64, 16..4096) sets the stack of
  every PARAS task in one place: the default size, and the minimum for tasks
  that ask for less (CA circuits, PVA monitor senders, device support). The
  build banner prints it. FreeRTOS OSAL: new `PARAS_TASK_STACK_MIN_BYTES`
  floor (0 = none, so other targets are unchanged).

## [4.10.7] - 2026-12-03

### Fixed
- ZynqMP board: the IOC crashed (data abort in `free()`, task `IP-task`) as
  soon as a PVA monitor was active. Each PVA connection's monitor sender task
  (`PVAMonitorTx`) had an 8 KB stack, too small on the A53; it ran past its
  stack into the heap (task stacks come from the heap) and the damage surfaced
  later in another task's `free()`. Linux never showed it because Linux
  threads ignore this size. Default is now 32 KB; the ZynqMP build uses 64 KB
  for it and for the CA circuit tasks (`PARAS_MONITOR_SENDER_STACK_BYTES`,
  `PARAS_CA_TASK_STACK_BYTES`), the same as every other PARAS task.

### Added
- The board fault report now also lists every task's least-ever free stack,
  marking any task that came within 512 bytes of running out.

### Note
- 4.10.6's malloc-lock change is kept (harmless) but was not the cause: the
  thread-safe lock was already linked.

## [4.10.6] - 2026-12-03

### Fixed
- ZynqMP: heap corruption under network load (crash in newlib `_free_r`
  in the IP task, found with the 4.10.5 fault report; also the earlier
  silent hangs and the TIFRLinac collapse). The platform's thread-safe
  `__malloc_lock/__malloc_unlock` (port/newlib_lock_freertos.c) were not
  linked: newlib's malloc pulled libc's no-op mlock.o in the same archive
  pass. The image now links with `-u __malloc_lock -u __malloc_unlock`, so
  the FreeRTOS versions are taken.

### Added
- `memstat` reports whether the malloc lock really stops the scheduler
  ("malloc lock: FreeRTOS (thread safe)" / "NO-OP").

## [4.10.5] - 2026-12-03

### Added
- ZynqMP: fault report (`tools/freertos-zynqmp/port/paras_fault.c`). A data
  abort, undefined instruction or SError used to stop the board silently (no
  console, no ping); now the console shows the exception class, ESR, the
  faulting instruction (ELR), the address it touched (FAR), the running task,
  and the addr2line command to find the source line. Built with the
  application: no platform rebuild needed.
- HAL zynqmp: an interrupt line that fires continuously (handler not clearing
  its source) is disabled after 20000 runs within one tick, with a message,
  instead of freezing the CPU.

## [4.10.4] - 2026-12-03

### Fixed
- FreeRTOS: an IOC with DTYP "Driver" records hung after "database ... dbd"
  on the board. The database (and so record initialization) is loaded
  before the scheduler starts, and the DTYP "Driver" init started the
  drivers right there: the AXI DMA reset sleeps and its FIFO drain waits on
  an event, which cannot work before the scheduler runs. Drivers are now
  started from a short-lived task, "DrvStart" (`Driver::startAllDeferred()`),
  which runs as soon as tasks run.
- DTYP "Driver" input records (longin, stringin, bi, waveform, ai with a
  float64 parameter) start with the driver's current value instead of
  UDF until the first publish.

## [4.10.3] - 2026-12-03

### Fixed
- `axidma-loopback`: the driver task (acquisition priority, FreeRTOS 25)
  could starve the records and the network on the board in continuous
  mode with PERIOD_MS 0, and in polling mode (busy-wait with a yield that
  only reaches equal priorities). It now sleeps at least 1 ms per
  continuous period, polls at most 200 us before sleeping 1 ms per poll,
  and the engine reset waits by sleeping.
- FreeRTOS ZynqMP: `monotonicMicroseconds()` counted 1 ms scheduler ticks;
  it now reads the A53 generic timer (CNTPCT_EL0/CNTFRQ_EL0), so transfer
  times and MBPS are measured in microseconds.

### Added
- `axidma-loopback` parameter BURST (1..64): transfers per continuous period
  (record `$(P)BURST` in axidma.db).
- `dma_test`: on a reset failure, the four control/status registers and
  which case it is (no core at the address, clock/reset, write path, error).

## [4.10.2] - 2026-12-03

### Added
- `make help` (config/help.mk): build and run instructions by topic -
  `help-platforms`, `-configs`, `-devices`, `-records` (generated from
  components.mk, with y/n for the current selection), `-db`, `-examples`,
  `-tools`, `-qt`, `-sim`, `-hal`, `-framework`, `-zynqmp`, `-tests`,
  `help-all`. Works for every OS without its SDK installed.

### Changed
- Build banners are not printed for `make help*`; missing RTOS SDKs (uC/OS-III,
  RTEMS BSP, ZynqMP platform, slirp) no longer stop `make help`.

## [4.10.1] - 2026-12-02

### Fixed
- ZynqMP: the network could collapse under load (a GUI subscribing to
  hundreds of PVs): FreeRTOS+TCP printed "emacps_handle_error: Receive
  buffer not available" and "Network buffers: N lowest N" through a
  busy-waiting UART printf from its two top-priority tasks, starving the
  receive path, which made it print more. FreeRTOS_printf is now
  non-blocking (`port/paras_netlog.c`: RAM ring, low-priority writer,
  drops counted).
- BZ10V2: GEM receive ring 64 -> 256 descriptors, network buffers
  512 -> 1024, to absorb subscription bursts.

### Added
- Driver bring-up programs on the board: `ZYNQMP_TEST_SRC=<test.cpp>` builds
  a BOOT.BIN (or `zynqmp-test`: the ELF) whose `main()` runs as the single
  task `drvtest` (priority `ZYNQMP_TEST_PRIORITY`, default 25) instead of
  the IOC; the same program runs on a PC with the sim backend.
  `examples/hal/bz10v2-axidma/dma_test.cpp` (AXI DMA loopback, step by step
  PASS/FAIL, throughput) and `make test-drvtest` (it, on the sim board, also
  in `make test`). docs/HAL.md section 7.
- FreeRTOS shell commands `netstat` (network buffers free/lowest/in use,
  socket list), `memstat` (heap), `tasks` (state, priority, free stack).

## [4.10.0] - 2026-12-02

Hardware abstraction and driver support: drivers written once for the
ZynqMP board and tested on a PC.

### Added
- **HAL** (`Hal/`, docs/HAL.md): `paras::hal::Region` (bounds-checked MMIO),
  `Interrupt` (attach/enable/disable/count), `Event` (signal from an
  interrupt handler, timed wait), `DmaBuffer` (CPU pointer + bus address,
  `syncForDevice`/`syncForCpu`), `Board` (ini board files: devices,
  `regs`, `irq.<line>`, `driver = <type> <instance>`).
- HAL backends: **zynqmp** (FreeRTOS on the Cortex-A53: Xil_In32/Out32,
  GIC-400 through the FreeRTOS port at a priority that allows FromISR calls,
  FreeRTOS binary semaphores, Xil_DCache maintenance on whole lines) and
  **sim** (Linux: register-level device models, level interrupts on a
  dispatcher thread, deliberately non-coherent DMA memory and non-pointer
  bus addresses so missing cache maintenance fails in tests).
- **Driver support** (`Driver/Driver.h`): `paras::Driver` with typed named
  parameters (int32, float64, string, int32[], float64[]), per-parameter
  alarms and time stamps, `publish()` to process I/O Intr records,
  overridable writes, a type registry and creation from the board file.
- Generic device support **DTYP "Driver"** for ai, ao, bi, bo, longin,
  longout, mbbi, mbbo, stringin, stringout and waveform, link
  `"@<driver> <PARAM>"`; `dbior driver` prints the board and the drivers.
- **Xilinx AXI DMA 7.1** (simple mode) engine and the `axidma-loopback`
  driver for the BZ10V2 design_2 (MM2S -> AXI4-Stream FIFO -> S2MM):
  interrupt or polling mode, patterns, continuous mode, throughput,
  error/timeout recovery with FIFO drain. Sim model `axi-dma-loopback` with
  fault injection (decerr, corrupt, stall, noirq).
- `examples/hal/bz10v2-axidma`: board file for the board and for sim,
  `axidma.db`.
- `paras-ioc -b board.hal`, `Ioc::loadBoard()`; `PARAS_BOARD` for other
  Linux IOCs; ZynqMP image: `ZYNQMP_ROOTFS_BOARD` (installed as
  `/paras/board.hal`) and `ZYNQMP_ROOTFS_MACROS` (macros substituted into
  the image's database).
- Options `PARAS_HAL`, `PARAS_DRIVER`, `PARAS_DRIVER_AXIDMA`,
  `PARAS_DEVICE_<REC>_DRIVER` (left out on targets without a HAL backend;
  menuconfig section "HAL and drivers").
- Tests: `make test-hal` (unit, sim backend), `make test-hal-ioc` (IOC
  over pvAccess), `make check-hal` (zynqmp backend type-checked against the
  FreeRTOS/Xilinx declarations); in `make test` and `make check-configs`.

### Changed
- `make install` also installs `Hal/` and `Driver/` headers and
  `examples/hal`; pkg-config gains the `hal` variable and the backend define.
- `config/minimal.config` leaves out the HAL and the drivers.

## [4.9.0] - 2026-12-02

First release of **PARAS-FRAMEWORK**: PARAS installed once and used as a
framework by IOC applications and support modules in their own repositories.

### Added
- **PARAS-FRAMEWORK** (docs/FRAMEWORK.md): PARAS usable as an installed
  framework. `make install PREFIX=...` installs `libparas-framework.a` (IOC
  core, record/device support, the selected protocol servers, OSAL),
  `libParasClient.a`, the headers under `include/paras/`, the
  `paras-framework` pkg-config file and `paras-ioc`.
- `paras::Ioc` (Framework/ParasIoc.h): the IOC as one object: `addModule()`,
  `loadDbd()`, `loadDatabase(file, "P=..,R=..")` (macros `$(X)`, `${X}`,
  `$(X=default)`), `start()` (iocInit), `run()` (shell, SIGINT/SIGTERM),
  `stop()`; own shell commands; `paras::iocMain()` for a standard command line.
- `paras-ioc`: the standard IOC (as EPICS softIoc): `-m` macros, `-d` extra
  DBD files, `--no-shell`.
- Support modules out of the tree: `PARAS_MODULE(name, version) { ... }` registers
  device support and its DBD lines; `ioc.addModule(PARAS_MODULE_REF(name))`.
  Example module `sinegen` and application `linac-ioc` in examples/framework,
  built with pkg-config only; `make test-framework` (part of `make test` on
  Linux) builds and checks them over PVA and CA.
- `examples/framework/psu-support-app`: a complete external project (support
  module + IOC + simulator + end-to-end test) for a TCP power supply, laid
  out like an EPICS application: OSAL-only driver with a poll task,
  `SCAN "I/O Intr"`, device alarms (INVALID/COMM when the supply is lost),
  a module shell command (`psuReport`), database template with macros and
  defaults. Part of `make test-framework`.
- `DBParser::parseText()` and `PARAS_loadDeviceSupportDBDText()` (parse from memory).

### Fixed
- `make dist` no longer packs ParasQt build output (`tools/ParasQt/build`),
  ParasQt archives (`tools/ParasQt_*.tar.gz`), `.qmake.stash` or patch
  leftovers (`*.orig`, `*.rej`) found in the tree.

## [4.8.2] - 2026-11-30

### Fixed
- ZynqMP `zynqmp-bootbin`: the SD-card image held `PARASIOCTest`, which runs
  the IOC but has no shell, so the UART showed no prompt. The default is now
  the IOC with the UART shell for the selected protocols: `CAPVAServerDemo`
  (PVA+CA), `PVAServerDemo` (PVA only) or `CAServerDemo` (CA only).
  `ZYNQMP_BOOT_APP=<elf>` still picks any other application.

## [4.8.1] - 2026-11-30

### Fixed
- ZynqMP smoke test: it always started the network with the QEMU address
  10.0.3.15 (hard-coded `PARAS_NET_QEMU_DEFAULTS`), so on the BZ10V2 it
  ignored the board address and `NET_IP=...`. It now uses
  `FreeRTOSNetworkInit()`, the same set-up as the PARAS IOC (BZ10V2 default
  192.168.1.10). The PARAS IOC itself was not affected.

## [4.8.0] - 2026-11-30

Merges the BZ10V2 board fixes made on the 4.6.x line (4.6.1, 4.6.2) into
4.7.0; the 4.6.x line ends here.

### Added
- `make client-lib` (also part of `make`): builds
  `build/<OS>/libParasClient.a`, the native client library for applications
  built outside this Makefile (ParasQt). It always matches the headers of the
  same tree.

### Fixed
- BZ10V2: the SD-card image stopped right after the FSBL banner. The PMU
  firmware taken from the vendor platform (`qemu/pmufw.elf`) hangs the FSBL on
  the board. `make-bootbin.sh` now builds the image without PMU firmware, as
  the vendor's working Vitis image does (`PMUFW=<elf>` adds one). Verified on
  the board: FSBL hands off, the smoke test runs, KSZ9031 links at 1000 Mbps.
- BZ10V2: the board came up with the QEMU address 10.0.3.15 instead of
  192.168.1.10. The network defaults now live in each board's
  `bsp/<board>/xparameters.h`; CMake only overrides them when
  `PARAS_NET_*` / `NET_IP=...` is given, and `build.sh` always passes the
  values so an old CMake cache cannot keep a previous address.
- Smoke test: keeps waiting for the link instead of giving up after 30 s
  (on the board the KSZ9031 can need several autonegotiation rounds).

## [4.7.0] - 2026-11-27

### Added
- `paras-device-sim`: simulators for the site's StreamDevice instruments,
  one TCP port per device: Danfysik SYS-9100 (`SYS9100.proto`), Delta PSC232
  steerer (`steerer.proto`), Faraday cup (`fc.proto`), BPM selector
  (`beam.proto`); interlocks, local mode, delays and command log on stdin.
- Client: `Channel::putFields()` writes several fields of a pvAccess
  structure in one put request (both leaves of a group PV).
- `paras-keypad-test` and `Demo/KeypadSteering`: two-key X/Y steering of a
  Danfysik pair through the group PV `MAG01:XY`, tested end to end
  (`make test-keypad-steering`).

### Changed
- `paras::client::Channel` has a new virtual method (`putFields`):
  applications built against the client library must be rebuilt (a clean
  build) with this version.

### Fixed
- StreamDevice: `\$1`..`\$9` inside quoted strings are protocol arguments,
  as in EPICS StreamDevice (`out "AD \$1"`); they were sent literally.

### Known limitations
- StreamDevice: `%(record)` field redirection is not supported yet
  (`SYS9100.proto` sendRawQuery, `fc.proto` Rdchr1/Rdchr2).
- No `transform` record and no calcout `stream` device support; bi records
  refuse puts. `Demo/KeypadSteering/sys9100_paras.db` shows the
  replacements.

## [4.6.0] - 2026-11-27

### Added
- FreeRTOS ZynqMP: BZ10V2 board support (`tools/freertos-zynqmp/bsp/bz10v2`),
  from the vendor Vitis platform: GEM3, 33.333 MHz system counter, GEM clock
  divisors, DDR map, static IP 192.168.1.10/24.
- FreeRTOS+TCP patch: JLSemi JL2121 PHY (BZ10V2) and a generic IEEE PHY
  fallback; applied by `fetch-deps.sh` on every platform build.
- `tools/freertos-zynqmp/vendor/bz10v2`: the vendor's boot files (FSBL sources
  and pre-built BSP, PMU firmware, bitstream, XSA for reference).
- `scripts/build-fsbl.sh`: FSBL without Vitis from the vendor FSBL folder
  (NAND/QSPI/USB/TPM boot left out so it fits OCM without LTO).
- `scripts/make-bootbin.sh`: SD-card BOOT.BIN with the open-source bootgen
  (built on first use); board defaults for every part.
- `ZYNQMP_BSP=<board>` selects the board; each board builds into
  `build/FREERTOS_ZYNQMP_<BOARD>` (QEMU stays `build/FREERTOS_ZYNQMP`).
- `make ... ZYNQMP_BSP=bz10v2 zynqmp-bootbin`: BOOT.BIN with the IOC
  (`ZYNQMP_BOOT_APP` picks another ELF).

### Changed
- `tools/freertos-zynqmp/scripts/build.sh` has board presets (`BOARD=bz10v2`)
  and always runs `fetch-deps.sh` (clones once, applies `patches/`).

## [4.5.0] - 2026-11-24

### Added

- FreeRTOS on ZynqMP Cortex-A53 (BZ10V2; QEMU `xlnx-zcu102` for testing),
  built without Vitis: `make OS=FREERTOS FREERTOS_PORT=ZYNQMP`. Same FreeRTOS
  OSAL, demo mains and component selection as the POSIX simulator.
  - `tools/freertos-zynqmp`: the platform, built with CMake and
    `aarch64-none-elf-gcc` from Xilinx `embeddedsw` (`xilinx_v2026.2`:
    standalone BSP, GIC/GEM/UART drivers, FreeRTOS Cortex-A53 port) and
    FreeRTOS+TCP (`V4.4.2`, `xilinx_ultrascale` GEM driver), fetched at pinned
    versions by `scripts/fetch-deps.sh`. Hand-written board description
    `bsp/qemu-zcu102`; tick from the ARM generic timer; one heap (heap_3).
  - `make OS=FREERTOS FREERTOS_PORT=ZYNQMP zynqmp-platform` builds it;
    `scripts/run-qemu.sh` runs images in QEMU with PVA/CA ports forwarded.
  - Database and DBD are linked into the image as a read-only archive
    (`/paras/ioc.db`, `/paras/parasSupport.dbd`), as on RTEMS.
  - The IOC clock is set from the ZynqMP RTC at boot when it holds a valid
    time (QEMU: host time).
  - Settings in `config/freertos_zynqmp.mk`; guide
    `docs/FREERTOS_ZYNQMP_GUIDE.md`. Verified in QEMU: PVA GET with pvxs over
    UDP and TCP (name-server) search.
- `FREERTOS_PORT` selects the FreeRTOS port: `POSIX` (default, unchanged) or
  `ZYNQMP`.

### Fixed

- FreeRTOS OSAL time: no shift-count warning when `TickType_t` is 64 bits
  (ZynqMP A53); behaviour unchanged.

### Known limitations

- ZynqMP: the BZ10V2 board description (`bsp/bz10v2`) is still to be created
  from the vendor BSP; only the QEMU board is included.
- QEMU user networking needs the search settings described in the guide
  (separate host UDP ports, host IP instead of 127.0.0.1).

## [4.4.0] - 2026-11-22

### Added

- PVA server: SEARCH over TCP (name-server search, `EPICS_PVA_NAME_SERVERS`).
  Clients configured for TCP search only (p4p/pvxs with `EPICS_PVA_AUTO_ADDR_LIST=NO`)
  now find the IOC; before, the request was logged as
  "Ignoring unsupported command 0x03" and the client timed out.
- LLRF controller demo: a network driver (`@net`, `Demo/LLRFController/LLRFNetDriver.*`)
  so an external controller model drives the IOC's PVs over TCP, and
  `tools/llrf_cavity_sim.py`, a pulsed-cavity model (baseband envelope
  equation, PI feedback with anti-windup, klystron saturation, detuning, beam
  loading) that serves 4 x 4096-sample frames and readback registers with
  `--serve`. New database `llrf_controller_net.db`; guide
  `Demo/LLRFController/README_NET.md`.
- FreeRTOS OSAL: `ITcpSocket::connect()` (TCP client) with `FreeRTOS_connect()`.
- `tools/llrf_pv_sim.py` and `llrf_controller_soft.db`: the same cavity model as
  a PVA client of an IOC with Soft Channel LLRF PVs (reads setpoints, writes
  readbacks, status and waveforms); no device support involved
  (`Demo/LLRFController/README_SOFT.md`).

## [4.3.0] - 2026-11-21

### Added

- Task priorities in the OSAL: `createTask(..., priority)` on a 0-99 scale
  (EPICS-style, higher runs first) with named levels, mapped onto FreeRTOS,
  uC/OS-III, RTEMS and Linux (SCHED_FIFO when `PARAS_LINUX_RT_PRIORITIES=1`
  and permitted). Every PARAS task has a priority: acquisition above the
  scan tasks, the scan tasks above device I/O, network tasks lowest
  (docs/PRIORITIES.md). Work queues take a priority too.
- PRIO for records: one periodic-scan task and one I/O-scan task per
  priority (LOW, MEDIUM, HIGH). Tasks for MEDIUM/HIGH start only when a record
  uses them. An unknown PRIO refuses the database.
- `osal::monotonicMicroseconds()` for latency measurement (BSP hooks
  `PARAS_FREERTOS_MONOTONIC_US()`, `PARAS_UCOS_MONOTONIC_US()`).
- Input waveforms: a waveform whose device support takes INP reads from it
  (FTVL DOUBLE), including asynchronous completion.
- PARAS tutorial part 3, an LLRF controller IOC (Demo/LLRFController):
  device support `DTYP "LLRF"` for ai, ao, bi, bo, longin, longout, waveform
  and ndarray, an in-process simulated controller (cavity model, 100 frames/s
  of 4 x 4096 samples), the database, interrupt-to-record latency
  instrumentation and `make test-llrf`.

### Fixed

- paras-danfysik-sim: CMD answers " REM" / " LOC" with the leading space a
  real Danfysik supply sends (it answered without).
- docs/EPICS_SEMANTICS.md still said there is no PACT (true until 4.1.0), and did
  not say that field channels (`REC.FIELD`) are served over CA only.

## [4.2.0] - 2026-11-19

### Changed

- Code built into an RTOS image now reaches the operating system only
  through the OSAL:
  - `osal::Atomic<T>` (OSALAtomic.h) replaces `std::atomic` in the IOC,
    scanner, CA and PVA servers. It accepts only types the CPU updates
    without a lock (bool, integers up to pointer size, enums, pointers), so a
    64-bit atomic on a 32-bit target is a compile error instead of a hidden
    libatomic lock.
  - Modbus timeouts use `osal::monotonicMilliseconds()` instead of
    `std::chrono::steady_clock`, which needs a monotonic clock from the C
    library that a bare FreeRTOS image may not have.
  - The log/console lock (`g_logMutex`) is an OSAL recursive mutex on every
    OS; on FreeRTOS and RTEMS it was a `std::mutex`, which with a
    single-threaded newlib does not lock at all. `osal::LogGuard` replaces
    `std::lock_guard` for it.
  - Unused `<arpa/inet.h>` and `<thread>` includes removed from the PVA
    server.
- Interrupt-context contract (expert review of `requestFromIsr()`):
  - `osal::Atomic<T>` now checks at compile time that its exact type is
    always lock-free on the target (`ATOMIC_*_LOCK_FREE == 2` for its size),
    not only bool/int/pointer, and documents that it and
    `IEvent::signalFromIsr()` are the only OSAL primitives an ISR may use.
  - `IEvent::signalFromIsr()` documents its guarantees on every port (never
    blocks, allocates or locks) and each port's conditions: FreeRTOS ISR
    priority at or below configMAX_SYSCALL_INTERRUPT_PRIORITY; uC/OS-III
    OSIntEnter/OSIntExit and the semaphore created at the first wait; RTEMS
    simple binary semaphore; Linux not for POSIX signal handlers.
  - uC/OS-III event: the "created" flag read by signalFromIsr() is an
    `osal::Atomic<bool>` (was `volatile bool`).
  - The I/O scan task checks its lists before waiting instead of after, so a
    request whose wake-up was dropped (uC/OS-III, if the scanner is started
    before OSStart()) is still served at once. Test in test-epics-semantics.
- New `make check-osal`, run by `check-configs`: fails if IOC, Scanner, CA,
  PVA, DeviceSupport, RecordSupport, Registry, Shell or Core use native
  threads, mutexes, atomics, clocks, sleeps or sockets. Host programs
  (client library and tools, archiver, simulators, tests, Linux demo mains)
  are Linux-only and not checked.

### Removed

- `PVA/PVAProject.cpp`, an old prototype `main()` (with `std::thread` and its
  own `g_logMutex`) that the Makefile never built but an IDE project taking
  the whole PVA folder would have compiled.

## [4.1.0] - 2026-11-19

### Added

- OSAL: `IMutex::tryLock()` on every port (Linux, FreeRTOS, RTEMS,
  uC/OS-III), from the 3.2.0-OSAL review. On uC/OS-III an owner's tryLock
  nests like its lock(), so the caller's unlock() balances it.
- OSAL: `IWorkQueue` (`OSALWorkQueue.h`), a bounded work queue built only on
  OSAL task, event and mutex, from the 3.2.0-OSAL review. Test:
  test-osal-workqueue.

### Changed

- Asynchronous device support (EPICS PACT), from the 3.2.0-OSAL review:
  device support may start its I/O and return `kDevicePending`; the IOC
  keeps the record active (nothing stamped or posted, links wait, further
  scans skipped) until the device calls its completion, then finishes the
  record on the IOC worker. Only scans, events, I/O Intr and links may be
  deferred (`PVRecord::asyncPhase`); puts and DOL writes stay synchronous,
  so a client still gets the device's answer. DeviceSupport.h documents
  the contract.
- StreamDevice records use it: a scan runs the protocol on its port's own
  worker task (`OSALWorkQueue`, one per port), so a silent device no longer
  stops every periodic record in the IOC (before: one scan task, blocked for
  each record's ReplyTimeout in turn). A put during a scan's I/O wins over
  the scan's late result. Tests in test-stream: puts to a scanned output,
  one monitor update per scan, other records keep scanning while a device is
  silent.
- StreamDevice port ownership is an OSAL mutex taken with tryLock() (it was a
  flag), so on an RTOS the owning task gets priority inheritance.

## [4.0.0] - 2026-11-19

MAJOR: StreamDevice serial ports are removed (see Removed); connect serial
devices through a terminal server and give its host:port.

### Changed

- StreamDevice support is rebuilt on the OSAL (sockets, mutex, task, clock)
  instead of POSIX calls and the C++ threading library, so it builds and runs
  on FreeRTOS, uC/OS-III and RTEMS as well as Linux. The code is split by job
  (StreamParse, StreamProtocol, StreamFormat, StreamChecksum, StreamPort,
  DevStream) and commented.

### Removed

- StreamDevice serial ports (`serial:/dev/...`): connect serial devices
  through a terminal server. A bus address after the port in a link is now
  refused (it was ignored).

### Added

- OSAL: `ITcpSocket::receiveFor(data, size, timeoutMs)`, with one result on
  every OS (bytes, 0 when nothing arrived in time, -1 when closed), and
  `osal::monotonicMilliseconds()`. Implemented for Linux/RTEMS, FreeRTOS+TCP
  and the uC/OS-III simulator. Test: test-osal-receive.

## [3.0.0] - 2026-11-18

MAJOR: Channel Access writes beyond NELM are now refused (see Changed);
clients that relied on the silent truncation must send at most NELM elements.

### Added

- StreamDevice protocol files: device support `DTYP "stream"` for ai, ao,
  bi, bo, longin, longout, mbbi, mbbo, stringin and stringout, over TCP or a
  serial line (Linux), with I/O Intr on unsolicited messages, `@init`
  readback and alarms for COMM, TIMEOUT and CALC. Guide: docs/STREAM.md.
  Options PARAS_DEVICE_*_STREAM.
- paras-danfysik-sim, a simulator of the Danfysik System 8000 magnet power
  supply, and Demo/StreamExample (danfysik.proto, danfysik.db).
- Tests: test-stream-protocol (tests/StreamProtocolTest.cpp) and test-stream
  (tests/stream_test.py).
- Tests with misbehaving peers, for the error paths (MC/DC):
  tests/ClientPVAHostileTest.cpp and tests/ClientCAHostileTest.cpp (the
  clients against scripted fake servers), tests/pva_server_hostile_test.py
  (the pvAccess server against a misbehaving client),
  tests/ca_server_hostile_test.py (the CA server likewise),
  tests/ClientApiMcdcTest.cpp, tests/ArchiverConfigMcdcTest.cpp, plus
  tests/PVAWireMcdcTest.cpp, tests/IocSemanticsMcdcTest.cpp,
  tests/ParsersMcdcTest.cpp and tests/ca_field_sweep_test.py.
- tests/mcdc_justified.txt: decisions whose remaining conditions no test can
  pair, each with its reason; `make coverage-mcdc` reports MC/DC both raw and
  excluding them. The Modbus simulator (tools/modbus) is outside the measured
  scope.

### Changed

- MC/DC coverage (`make coverage-mcdc`): 70.5 % of condition outcomes
  excluding justified conditions (65.0 % raw), up from 43.9 % (41.3 %); line
  coverage 83.5 %.
- docs/MODBUS.md: a read value that does not fit the record (e.g. UINT32 into
  a longin) is clamped with MAJOR/HWLIMIT.
- The PARAS logo (docs/images/paras-logo.png) heads every document: the
  Markdown documents, the coverage reports and the technical report.
- Channel Access: a write with more elements than the channel holds (a
  waveform beyond NELM) is refused with ECA_BADCOUNT and nothing is written.
  It used to be truncated to NELM and reported as successful. PVA already
  refused such writes. paras-caput refuses before sending and says how many
  elements the channel holds; the PARAS CA client does the same.

### Fixed

- "Modbus TCP" device support: a record whose device alarm changed to
  another alarm of the same severity (for example COMM, then READ) kept the
  first alarm after the device recovered. It now clears.
- pvAccess server: one ARRAY request could abort the IOC. SET_LENGTH, or a
  PUT whose offset or stride reaches far beyond the array, made the server
  resize the array to the requested length (2 000 000 000 elements: 16 GB,
  `std::bad_alloc`) before the record could refuse it. Lengths beyond what one
  pvAccess message can carry (`PVA_MAX_MESSAGE_BYTES / 8` elements) are now
  refused first, without overflow in the offset arithmetic.
- pvAccess server: an RPC request reusing the request ID of a GET on a
  record (a channel without an RPC service) crashed the IOC: the request
  table is shared by all request kinds, so the GET's READY state passed the
  RPC check and the missing service was called through a null pointer. The
  RPC request is now refused ("does not support RPC"), as at INIT.
- pvAccess server: GET, PUT or MONITOR naming a channel ID the connection
  does not have (for example one just destroyed) closed the whole connection,
  disconnecting every other channel on it. The request is now refused with an
  error status and the connection kept; MONITOR START for such a channel is
  ignored.
- CA server: HOST_NAME or CLIENT_NAME after the first channel (or with a
  payload that is not a string) traced an uninitialised name buffer when
  `catrace 1` was on.
- pvAccess client: a value whose type ID is `enum_t` but which lacks
  `index` or `choices` crashed the client (a missing map entry was
  dereferenced). An enum is now recognised by its members only.
- Channel Access client: the text of a server's ERROR message was read as a
  C string past the end of the payload when the server did not end it with
  NUL; it is now bounded by the payload size.
- CA server: accepted connections now set TCP_NODELAY, so each small reply is
  no longer held back by Nagle and the client's delayed ACK (about 40 ms per
  request/reply pair).
- bi/bo records raise the state alarms ZSV, OSV and COSV (with LALM), as in
  EPICS; CA serves those fields.
- A `.STAT` input link reads the alarm condition (`LINK`, `HIGH`, ...), not
  the whole message.
- `dbgf` accepts EPICS field names (VAL, SEVR, STAT, EGU, ...) and shows an
  enum as its index and state string.

- `make coverage-mcdc` wrote no profiles (`llvm-profdata: *.profraw: No such
  file`) where compiler-rt's profile runtime is installed
  (libclang-rt-18-dev): the runtime writes at exit only when
  `__llvm_profile_runtime` is linked in, which the clang driver adds only when
  it links with `-fprofile-instr-generate`. The link now asks for it
  (`-Wl,-u,__llvm_profile_runtime`); the target stops with an explanation when
  no profile was written and prints how many were. `COVERAGE_MCDC_RUNTIME=builtin`
  forces tools/llvmprof/paras_profile_rt.c.
- `tests/archiver_test.py` timed out where the archiver is built with the
  MongoDB C++ driver: the smoke test expected the `mongodb` storage
  configuration to exit at once, as it does without the driver. With the
  driver it now stops the running archiver with SIGINT and checks a clean exit.

## [2.18.0] - 2026-11-17

### Added

- **Modbus TCP device support**, DTYP "Modbus TCP", for ai, ao, bi, bo,
  longin, longout, mbbi, mbbo, mbbiDirect and mbboDirect: any Modbus TCP
  device (PLC, power supply, meter, RTU gateway). Holding and input
  registers, coils, discrete inputs, register bits; UINT16, INT16, UINT32,
  INT32, FLOAT32, FLOAT64, BCD16 in four word orders. One connection task per
  device polls shared blocks (inputs never wait on the network; I/O Intr on
  change); outputs wait for the device's answer, read the device once at
  start (bumpless start) and refuse writes while it is away; reconnect with
  back-off. Alarms INVALID/COMM, READ, WRITE, HWLIMIT. `docs/MODBUS.md`,
  `Demo/ModbusExample/modbus_example.db`.
- `paras-modbus-server`: Modbus TCP server / device simulator (FC 1-6, 15,
  16; initial values, ramps; stdin commands set, get, mute, drop).
- Shell `dbior [driver]`: driver reports (Modbus TCP connections, state,
  counters).
- Device support can raise an alarm for a processing
  (`DeviceSupport::deviceAlarm`, maximize severity, as EPICS
  recGblSetSevr) and clear it when the condition ends.
- Tests: `make test-modbus-protocol` (74 checks, frames against the
  specification's examples), `make test-modbus` (35 checks over PVA or CA).

### Fixed

- PVAServerDemo (the PVA-only IOC) ignored `EPICS_PVA_SERVER_PORT` and
  `EPICS_PVA_BROADCAST_PORT` and always used 5075/5076, so a second IOC or a
  test on private ports could not be reached by clients. It now reads them,
  as CAPVAServerDemo and EPICS do. Found by the Modbus test in the PVA-only
  image.

### Changed

- CA alarm status: an alarm message "CONDITION: detail" maps to CONDITION
  (it mapped to SOFT), so device alarms carry detail for PVA and the right
  status for CA.
- The Modbus options are Linux only for now (`PARAS_TCP_CLIENT_OPTIONS`):
  RTOS images leave them out until the OSAL TCP `connect()` is implemented
  and tested there.

## [2.17.3] - 2026-11-17

### Added

- Coverage: `make coverage-mcdc` measures MC/DC with Clang/LLVM 18 (no
  GCC 14 needed). Same HTML report as `make coverage`, with MC/DC per file
  and per line and an "MC/DC gaps" list; `tools/llvmprof/paras_profile_rt.c`
  is used where compiler-rt's profile runtime is not installed
  (docs/COVERAGE.md). CA+PVA: lines 76.6 %, MC/DC conditions 29.3 %.
- Shell `listRPC`, SCAN "Event" examples in `tests/paras_full_check.db`
  and the RFQ-AI integration: see below.

### Fixed and changed

- Client tools: monitor, get, put and call callbacks captured stack variables
  by reference; a callback after the function returned (a disconnect while
  the context shut down, a reply after a timeout) used them.
  paras-camonitor/pvmonitor aborted at exit under the Clang build ("pthread
  mutex lock: assertion owner == 0"). They now own their state.

- Client tools: `paras-pvput`/`paras-caput` wrote input they could not read
  as 0 (`pvput PT:AI abc` set 0; `pvput PT:WF [1,2,3,4]` wrote 0; `1,2` wrote
  1). Arrays are now accepted as `1 2 3`, `1,2,3` or `[1,2,3]`; text for a
  number or an unknown enum state is refused, nothing written, exit 2. A PV
  that can hold several elements prints with its element count, as caget
  (`1 7`, `0` for empty), even when it holds one.

- IOC: a CA-only IOC refused a whole database containing PVA-only records
  ("PVRecordFactory failed" for the first ndarray). It now skips ndarray,
  structure and structureArray records not built in the image, with a
  warning, and loads the rest: `tests/paras_full_check.db` loads in CA-only,
  PVA-only and CA+PVA images. `make test-full-db` runs in the CA-only test
  suite too (73 checks over CA, the PVA-only ones reported as skipped).

- Shell: `listRPC` lists the RPC services the IOC serves over PVA (for
  `pvcall`) and the built-in `server` channel; a CA-only IOC reports that it
  serves no PVA. It reads PARASRegistry, where a running PVA server records
  itself, so CA-only programs keep no link dependency on PVA.
  `make test-shell-listrpc` (PVA and CA-only images). Closes the open item of
  the PARAS 1.0 report (R7).
- `tests/paras_full_check.db`: SCAN "Event" records, two on event 10 and one
  on the named event BEAM_ON; the checker posts them through the IOC shell
  (98 checks on CA+PVA, 77 on CA-only).

### Added (RFQ-AI)

- `Sim/rfq_ai`: RFQ-AI, an OPAL-backed surrogate of the `lehipa_linac30` RFQ
  (data extraction, run-0002 baseline, nine-case voltage/phase scan,
  training, ONNX, PVA bridge). Integrated with:
  - a scan surrogate (`training/fit_scan_surrogate.py`, numpy only):
    accelerated-beam energy and fraction, transmission and exit emittances
    from vane voltage and phase, leave-one-case-out errors, refused outside
    the scanned 76-84 kV / +-2 deg;
  - `controls/rfq_ai.db` (the input, prediction and status PVs) and a
    rewritten bridge: pauses between cycles (it looped without pause), input
    alarm and optional age checks (the age setting was read but not used),
    status PV, p4p or the PARAS client tools;
  - fixes: vane voltage stored as 80.14 in a volts field (now 80140 V);
    the OPAL path hard-coded in the scan runner; the template copy (now the
    beamline's); tests that needed PyTorch where they did not use it;
  - `make test-rfq-ai` (pytest and the bridge against an IOC), part of the
    CA+PVA test suite; skipped without numpy/pandas.
  - scan in batches with beam current: `training/propose_next_batch.py`
    (space-filling, or where a Gaussian process is least certain),
    generator `current_mA`, explicit case lists, `--stop-after-rfq`
    (tracking ends at the RFQ exit), existing cases kept;
    `simulation/extract_scan_cases.py` (every case, PARAS readers, no h5py);
    the fit selects its terms by leave-one-out error; `RFQ:BEAM:CURRENT`.
  The OPAL case directories (~700 MB) are not in the archive.

## [2.17.2] - 2026-11-14

### Added

- **Hybrid archiver storage** (`storage.type: "hybrid"`): numeric waveforms
  go to an HDF5 file (`storage.waveform_file`, layout appendable-v3: one
  chunked, extendible stream per PV and length, commit markers, recovery of
  incomplete rows, deterministic event ids so a spool replay appends nothing
  twice); everything else goes to MongoDB. Needs the HDF5 library.
- **`mode: "both"`**: monitor updates plus a periodic scan; every value
  document and HDF5 row records its `acquisition` (`monitor`/`scan`).
- HDF5 columns `alarm_severity` and `alarm_status` per waveform row; a stream
  written before them gets them on open (older rows -1, "not recorded").
- `storage.waveform_references` (default `false`): also store, per waveform,
  a reference document in MongoDB (time, alarm, acquisition, file/group/row;
  no samples). The default is split storage: no waveform document in MongoDB.
- `tools/paras_archiver_healthcheck.py` (MongoDB, HDF5, spool, disk) and
  `tools/paras_waveform_inspect.py` (streams, continuity, time steps,
  monitor/scan split, row statistics), replacing the scripts with fixed paths.
- `ArchiverHDF5Test` (both storage policies, contents, alarm columns, replay
  after a restart, uncommitted-row recovery, alarm columns added to an older
  stream), run by `make test-archiver` when HDF5 is found; otherwise
  `check-archiver-hdf5` compiles the hybrid code against `tests/hdf5stub`.
- `Archiver/archiver-hybrid.example.json`; `archiver.example.json` is a plain
  MongoDB configuration again, so it runs without HDF5.

### Fixed

- A waveform's alarm severity and status were stored nowhere in hybrid mode
  (the reference document was built and dropped). They are now HDF5 columns.
- The in-memory duplicate index grew by one entry per waveform for as long as
  the archiver ran, and was rebuilt from every row of the file at start. It
  now keeps the last 8192 ids of each stream (enough for any spool replay).
- `mode: "both"` with a `deadband`: the scan baseline was filtered by the
  deadband. The deadband now applies to the monitor updates only.
- A bad `mode` was reported as `must be "monitor" or "scan"`; it now names
  `both` too.
- HDF5 detection: besides pkg-config `hdf5`, also `hdf5-serial`
  (Debian/Ubuntu) and the header alone (RHEL `hdf5-devel` has no .pc file);
  `ARCHIVER_HDF5_PREFIX` for conda or source installs.
- `docs/ARCHIVER.md` described layout v2 and references in MongoDB; it now
  describes what the archiver writes.
- IOC: an output record (ao, longout, bo, mbbo, mbboDirect, stringout)
  converted and wrote only on a client put or a closed-loop DOL. Processed
  any other way (PINI, SCAN, FLNK, a PP link) it sent a stale RVAL through
  a Raw Soft Channel OUT link (0 at start) and skipped the drive limits.
  As in EPICS it now converts and writes on every processing.
- IOC: longin/longout alarm limits (HIHI..LOLO) never raised an alarm: their
  int32 limits were read as "not set". They now alarm as ai/ao do.
- IOC: waveform display and control limits were always 0 (PVA
  display.limitLow/High, CA .LOPR/.HOPR and DBR_CTRL); they now come from
  LOPR/HOPR.

- IOC: a second IOC on the same machine stopped with "cannot listen on TCP
  port 5064" (CA) or failed to open TCP 5075 (PVA). As EPICS rsrv and pvxs,
  it now serves on a free TCP port and announces it in search replies and
  beacons (UDP search ports are shared). Linux and RTEMS; `docs/CA_SERVER.md`.

### Added (records)

- `tests/paras_full_check.db`: every record type, DTYP and supported field
  group, wired with links so each device support runs; `make test-full-db`
  (part of the CA+PVA test suite) loads it and makes 92 checks over CA and
  PVA (`tests/paras_full_check.py`). Its IOC runs on private ports, so other
  IOCs on the machine may keep running.
- `make test-port-fallback` (`tests/port_fallback_test.py`): two IOCs with the
  same ports, both found over CA and PVA.

## [2.17.1] - 2026-11-13

### Fixed

- **RTEMS build: `M_PI` not declared in `IOC/CalcEngine.cpp`.** The calc
  engine's `PI`, `D2R` and `R2D` used `M_PI`, a POSIX extension that glibc
  provides but newlib (RTEMS) hides in strict ISO C++ (`-std=c++17`); Linux
  builds could not show it. The constant is now defined in PARAS.
- `make_paras_linac.py` (30 keV linac) refuses an empty `--opal` (as from
  `"$(which opal)"` with OPAL not on the PATH, which made `mpirun` fail with
  an empty executable) and warns when the given program is not found here.
- The 30 keV linac's README: SL1 and SL3 are the sensitive LEBT knobs of
  the corrected match (2 % off costs 3-4 points of capture), not SL3 alone.

### Added

- `make check-portability` (run by `make test` and `make check-configs`):
  refuses C-library extensions that newlib hides in strict ISO C++, such as
  the M_PI family of math constants, in the code that runs on an RTOS.

## [2.17.0] - 2026-11-12

Command-line tools on the PARAS client.

### Added

- **`paras-caget`, `paras-caput`, `paras-camonitor`, `paras-cainfo`,
  `paras-pvget`, `paras-pvput`, `paras-pvmonitor`, `paras-pvinfo`,
  `paras-pvcall`**: the EPICS tools' functions over the PARAS client, without
  an EPICS installation. One program (`build/<OS>/paras-client`, also usable
  as `paras-client <tool> ...`) with a hard link per tool name. Values,
  enums by state name or index, strings, arrays, time stamps and alarms,
  group PVs and any pvAccess value as JSON, the pvAccess type tree, RPC with
  an NTURI query; puts wait until the IOC has processed them; monitors run
  until Ctrl-C or `-c N` and report disconnects. Exit codes 0, 1 (a PV
  unreachable or an operation failed), 2 (usage). docs/CLIENT.md.
- **menuconfig: "Clients and tools"** with `PARAS_CLIENT` (the client
  library) and `PARAS_CLIENT_TOOLS` (the tools, requiring the client), both
  on by default. They are host programs: built with `OS=LINUX`, not built
  for an RTOS image (`PARAS_HOST_ONLY_OPTIONS`; menuconfig shows them as
  Linux only there), so RTOS builds need no configuration change.
- `test-client-tools` (`tests/client_tools_test.py`, in the CA+PVA tests):
  every tool against a PARAS CA+PVA server.
- `config/pva.config`: the pvAccess-only preset (PVA server, no Channel
  Access), alongside `ca.config` and `ca_pva.config`; the same selection as
  the defaults, stated explicitly.

### Changed

- menuconfig explains an option unavailable on this OS with "Linux only"
  before any missing requirement, since no other choice can lift it.

## [2.16.4] - 2026-11-12

Documentation for running PARAS, and the 30 keV linac in the simulation.

### Added

- **`Sim/beamlines/lehipa_linac30/`: a 20 MeV proton linac with the MEHIPA
  LEBT at 30 keV** (P. Priyadarshini et al., J. Phys. Commun. 9 (2025) 045001):
  three solenoids and a 30 degree dipole (both pole faces 12.8 degrees), a
  synthetic 30 keV RFQ to 3 MeV, MEBT and two DTL tanks to 20 MeV, with the
  scripts that design, tune and generate it (`make_paras_linac.py`;
  `--maps` writes the RFQ, buncher and DTL maps). The solenoid maps are a
  reconstruction at the paper's 15.2 cm effective length. Checked against
  OPAL 2024.1: with the original maps, OPAL and the bundled tracker agree on
  the accelerated beam (46.7 % against 47.4 % at 20.16 MeV). The template
  works around two OPAL 2024.1 findings (elements before a bend placed by
  ELEMEDGE are misplaced; LEBT apertures removed the whole beam), both
  documented in the beamline's README.
- `Sim/tests/test_beamlines.py` (in `make test-sim`): every bundled beamline
  loads, generates its database, and has a setting for every template
  placeholder and a placeholder for every setting; `lehipa_linac30`
  regenerates from its scripts identically to the repository files.
- **Step-by-step guides.** `README.md` rewritten as an overview of the
  whole system (IOC, CA and pvAccess servers, client, archiver, simulation,
  OSAL ports, configuration) with quick starts. `docs/ARCHIVER.md`: MongoDB
  and its C++ driver, building and checking, configuration, running, the
  status line, queries, running as a systemd service, troubleshooting, and
  measured throughput (MongoDB 8.0: 11 000-12 000 documents/s on a shared
  system disk). `Sim/README.md`: prerequisites, preparing a beamline, IOC,
  runner, runs, results, snapshots, reports, disk space, the bundled
  beamlines, and troubleshooting from real OPAL runs.

### Changed

- `make dist` leaves out run directories and generated field maps in
  `Sim/beamlines/*/`.

## [2.16.3] - 2026-11-12

### Fixed

- **pvAccess client: endless ECHO ping-pong when liveness probes crossed**
  (found on a site VM with 2.16.2). When the client's and the server's probes
  crossed, the PARAS server took the client's probe as its answer and then
  treated the client's answer as a new probe, which it mirrored; the client
  answered that again, and so on: about a million ECHO messages in seconds.
  An ECHO bringing back, within 5 s, the bytes the client has just answered
  is now recognised as that answer bouncing and is not answered again. The
  client also probes later, at 60 % of the connection timeout (18 s by
  default, at least 2 s before the timeout), after a PARAS server's own 15 s
  probe, so probes rarely cross at all.

### Added

- `tests/pva_echo_crossing_server.py`: a minimal pvAccess server that forces
  crossing probes. The archiver test runs `paras-archiver` against it: fewer
  than 50 ECHOs in 12 s, the bounce recognised, no connection lost (2.16.2:
  over a million).
- `client_pva_test.py` counts the server's ECHO messages during the PVA
  client test and fails on a ping-pong.

## [2.16.2] - 2026-11-12

Three pvAccess client fixes, found by the archiver on a site installation.

### Fixed

- **pvAccess client: idle connections were dropped every 60 s.** The client
  did not answer the server's own ECHO liveness probes, and a server closes a
  connection whose probes go unanswered (PARAS after about 60 s); the client
  reconnected 0.7 s later. For the archiver this meant a disconnected and a
  connected event, and the first value again, for every PVA PV every minute
  without traffic. The client now answers the server's probes with the same
  bytes. Its own probes carry a marker, so an answer is recognised by its
  content: crossing probes cannot deadlock.
- **pvAccess client: servers on another host could not be reached.** A
  search response naming the IPv4-mapped unspecified address (0.0.0.0, a
  server listening on all interfaces, as PARAS and EPICS servers report) was
  taken literally, so the client connected to its own host. It now means the
  address the response came from. On one host this went unnoticed, because
  0.0.0.0 reaches the local host.
- **pvAccess client: with a short EPICS_CA_CONN_TMO, idle connections were
  dropped** before the first probe (sent after 15 s). Probes are now sent at
  half the connection timeout, at most every 15 s.
- `ArchiverMongoTest`: the check that `t` is a BSON date used a `$type`
  filter, which `bsoncxx::from_json` reads as legacy extended JSON for binary
  data; it now uses a date range (found on mongocxx 3.11.1 with MongoDB 8.0).

### Added

- `PARAS_CLIENT_DEBUG=1`: the pvAccess client reports connection losses
  with their reason, and liveness probes, on stderr.
- `ClientPVATest` keeps a connection quiet for 70 s.
- `make archiver-bench` (`tests/ArchiverBench.cpp`, `tests/archiver_bench.py`):
  archiver throughput with N calc records counting up on a PARAS IOC, over CA
  or PVA, to memory, files or MongoDB; reports the IOC's updates, the updates
  received, documents stored, losses and CPU time.

## [2.16.1] - 2026-11-12

The archiver on a site's own MongoDB C++ driver installation.

### Fixed

- **The MongoDB driver was found only through pkg-config**, so a driver
  installed under its own prefix (for example
  `/usr/local/share/mongo-c-driver`, headers in `include/*/v_noabi`,
  libraries in `lib64`) was not used and `"type": "mongodb"` stopped at
  start. The build now also takes `ARCHIVER_MONGO_PREFIX=<dir>` and looks in
  well-known prefixes; the library directory is recorded in the program
  (rpath), so no `LD_LIBRARY_PATH` is needed.
- **mongocxx before 3.6 could not compile the MongoDB storage**: the
  time-series collection is now created with the generic `create` command,
  available in every 3.x driver. A server without time-series collections
  (before MongoDB 5.0) gets an ordinary collection instead of an error.

### Added

- `make archiver-info`: whether the driver was found, where, with which
  flags, and its version.
- `make test-archiver-mongo` (`ArchiverMongoTest`): the archiver against a
  running MongoDB and a PARAS CA+PVA server: storage writes read back with
  BSON dates, the collection type, a live CA and PVA archive (number,
  enumeration, group PV), and an unreachable server refused within seconds.
  Not part of `make test`, as it needs a MongoDB server.

## [2.16.0] - 2026-11-11

### Added

- **`paras-archiver`: the PARAS data archiver** (`Archiver/`,
  `docs/ARCHIVER.md`). Logs PVs over Channel Access or pvAccess, chosen per
  PV, to MongoDB through the C++ driver (mongocxx), or to daily JSON-lines
  files. One MongoDB extended-JSON document per reading and per connection
  change: IOC time stamp with nanoseconds, PV, protocol, value (enumerations
  as index and choice), the complete pvAccess structure for group PVs and on
  request, alarm, and receive time. Monitor or periodic scan per PV;
  deadbands on numeric values (alarm changes always stored). MongoDB
  collections are created as time-series collections.
- Outages of the storage lose nothing while the spool has room: batches are
  spooled to disk, new batches queue behind them, and the spool is replayed
  oldest first, so documents arrive in order; a spool left by an earlier run
  is replayed at start.
- `ArchiverTest` and a smoke test of the program, against a PARAS CA+PVA
  server; `check-archiver-mongo` compiles the MongoDB storage against
  stand-in headers on hosts without the driver.
- `ARCHIVER_MONGO=y|n` (default: found with pkg-config); with the driver the
  archiver is compiled as C++17.

## [2.15.0] - 2026-11-11

The client core gets its pvAccess provider: the basis for the MongoDB data
archiver and the MASAR connection that follow.

### Added

- **pvAccess client provider** (`Client/ClientPVA.cpp`), behind the same API
  as Channel Access. `pva://NAME` and `ca://NAME` choose the protocol; plain
  names use `Config::defaultProvider` (`PARAS_CLIENT_PROVIDER`). Standard
  search and handshake (EPICS_PVA_ADDR_LIST, EPICS_PVA_AUTO_ADDR_LIST,
  EPICS_PVA_BROADCAST_PORT, EPICS_PVA_SERVER_PORT); get; put of numbers,
  text, arrays and enums (by index or choice name); monitors whose partial
  updates are merged into the complete value; RPC; reconnection with
  monitors re-established; segmented messages.
- **`Structure`**: complete pvAccess values of any type (group PVs, NTTable,
  RPC arguments and results), read by path, built with `set()`, and
  converted to JSON. `Data::structure` carries it with every reading.
- `Channel::protocol()` and `Channel::rpc()`.
- `ClientPVATest`: every value type, enums, monitors and cancel, a group PV
  with partial updates, RPC, CA and PVA on the same record, a missing PV,
  the default provider, many channels, and reconnection after a server
  restart.

### Fixed

- **PVA server: a GET, PUT or MONITOR on an RPC service closed the whole
  connection**, dropping every other channel of that client (for example
  after `pvget` on an RPC channel). The request is now refused with an error
  status and the connection stays up.

### Changed

- `docs/CLIENT.md` describes both providers.

## [2.14.0] - 2026-11-09

### Added

- **`Sim/run_report.py`: one-page PNG run reports** from a run directory
  (or from a statistics and a phase-space file): the run's record from
  run.json, the result along s converted exactly as the twin publishes it,
  and the phase-space dump nearest `--snap-s` with its statistics. The
  snapshot is checked like `SNAP:*` (particle mass, IDs, units).
- `RunReportTest`: real OPAL files, a run directory, snapshot position,
  missing statistics, wrong particle mass (SKIPPED without matplotlib).

## [2.13.0] - 2026-11-08

Safeguards from the first OPAL runs on a user's machine.

### Added

- **Twin database identity.** `make_sim_db.py` writes `STATUS:DB_ID`
  (PARAS version and the first 16 hex digits of the SHA-256 of the
  database). The runner computes the identity it expects (beamline, prefix,
  array sizes, PARAS version) and refuses to start on a mismatch or a
  missing identity, with copy-and-paste commands to regenerate the database
  and restart the IOC (exit code 2; `--skip-db-check` to override). Found
  when an IOC kept a database from an older PARAS (CTRL:NPART 100000 instead
  of the input's 10000). Beamline-file fields that do not reach the database
  (engine command, completed_log_pattern) do not change the identity.
- Database generation in the package (`sim_runner/twindb.py`); the
  `make_sim_db.py` command is unchanged.

### Changed

- **numpy is loaded only for particle snapshots**: the runner starts and
  runs without it; a snapshot request then reports that numpy is needed.

### Tests

- Database identity (match, changed limits, other particle count, no
  identity, command edits keep it); a run without numpy.

## [2.13.0] - 2026-11-07

Safeguards from the first OPAL runs on a user's machine.

### Added

- **Database identity check.** `make_sim_db.py` writes `STATUS:DB_ID`
  (PARAS version and a hash of the generated database); at startup the
  runner computes the identity it expects (beamline, prefix, array sizes,
  PARAS version) and refuses to start on a mismatch or a missing identity,
  with the commands to regenerate the database, valid from the current
  directory (`--skip-db-check` to skip). An IOC running an older PARAS's
  database had silently started runs with 10 times the intended particles.
  Beamline edits that do not reach the database (engine command, patterns)
  keep the identity.

### Changed

- **numpy is loaded only for particle snapshots**: the runner starts and
  runs without numpy; a snapshot request then reports it missing.
- Database generation moved into `sim_runner/twindb.py` (shared by
  `make_sim_db.py` and the runner).

### Upgrading

- Regenerate twin databases with this version's `make_sim_db.py` (the
  runner says so if you forget).

## [2.12.3] - 2026-11-07

From a full OPAL run on a busy virtual machine (mpirun -np 2).

### Fixed

- **A slow IOC reply aborted the simulation.** One CA request exceeding the
  client's 3 s timeout was handled as an internal runner error: OPAL was
  killed and the run Failed. Communication errors (timeouts, lost
  connections) now never touch the engine: the runner logs the outage,
  reconnects (every 2 s), resends its state, run ID and heartbeat, and
  continues; the run completes normally. A request the IOC refuses
  (`PVRejected`) and file errors remain runner errors.
- **The runner republished every result array every 0.1 s** even when the
  engine had written nothing new (about 140 CA round trips per second while
  OPAL added a row every 2 s); arrays are now published only when new rows
  have arrived.
- A state change is now written to the IOC before the runner takes it as
  done, and the runner follows a started engine even if the writes after
  its start fail.

### Added

- `SIM_PV_TIMEOUT` (seconds, default 10, was a fixed 3 s).
- Tests: an IOC outage during a run; publication only on new rows.

## [2.12.2] - 2026-11-07

From the first full OPAL runs through PARAS (AWAGun-1, user's machine).

### Fixed

- **Engine failures were reported by the log's last line**, which was often
  decoration: a complete OPAL run whose MPI shutdown failed showed
  `ERROR 30: ------`. The message is now the line that explains the failure
  (skipping decoration, joining continuation lines), with the exit code:
  `exit code 1: mpirun has exited due to process rank 1 ... exiting improperly`.

### Added

- `completed_log_pattern` (OPAL-T, optional, off by default): a run whose
  engine exits with an error after its normal end (log matches the pattern,
  e.g. OPAL's final timings) is treated as finished; its result must still
  pass validation, including the tracking end, and the exit code is kept as
  a warning. For MPI shutdown errors after complete runs.
- The real engine.log of that run as test data; tests for both cases.

## [2.12.1] - 2026-11-07

Running OPAL through wrappers (as in OPAL's `.local` scripts).

### Fixed

- **STOP and ABORT did not reach an engine started through a wrapper.**
  STOP signalled only the process the runner started: through a shell
  without `exec` the engine kept running (its .stat kept growing) and the
  shell's death made the run Failed. ABORT did nothing once that process had
  exited, leaving an orphaned engine. The engine now runs as a process group:
  STOP and ABORT signal the whole group; a run has ended only when every
  process of the group has exited (zombies not counted); after STOP, an exit
  by SIGTERM counts as a normal stop.
- **CTRL:NPART started at 100000** whatever the engine input said; it now
  starts at the input's count (`npart_default`, recorded by
  `opal_import.py`).
- The test stand-in `fake_opal.py` handled only one-line `&data` namelists.

### Added

- Sim/README: the launch command, from an OPAL `.local` script.
- Tests: STOP through a shell without exec, a wrapper that exits while the
  engine runs on, ABORT after the wrapper has exited.

## [2.12.0] - 2026-11-07

Real OPAL statistics and phase space (OPAL 2024.1, AWA gun smoke test).

### Confirmed

- The `.stat` columns and units the OPAL-T adapter maps (s, energy, dE,
  mean_x/y, rms_x/y/s, emit_x/y/s, numParticles; m and MeV), read from a real
  file (46 columns, 39 rows) and named in OPAL's own regression criteria.
- `.stat` emit_x/y/s are **normalised** emittances: the last row equals the
  `.h5` dump's `#varepsilon` (not `#varepsilon-geom`).
- Snapshot statistics agree with OPAL's own (energy, spread, RMS sizes,
  centroids exactly; emittances to machine precision).

### Changed

- **Emittances follow OPAL's definitions**: normalised from position and
  beta*gamma momentum, geometric = normalised / <beta*gamma>; alpha and beta
  from the same moments. The angle-based form differed by 0.08 % (x, y) and
  0.8 % (z) in the gun.
- **Phase-space defaults are OPAL's names**: step attributes `SPOS`, `TIME`
  (were `S`, `Time`, from the synthetic file, which now configures them).

### Added

- Particle mass check: the file's `MASS` (unit `MASSUnit`) must match the
  beamline's, else the snapshot is refused.
- The full export records the step's attributes (`SPOS`, `RefPartR` ...;
  OPAL-T stores z relative to the reference particle).
- Emission recognised: a rising particle count is reported as emission, not
  as losses before the first output.
- The short-run validation message suggests the engine step limit (MAXSTEPS)
  or ZSTOP.
- **First independent H5hut fixture** (`Sim/tests/data/h5hut/AWAGun-smoke.h5`,
  written by OPAL; expected values are OPAL's own step attributes):
  `H5hutFixtureTest` now passes instead of being skipped.
- Real `.stat`, `.h5` and inputs in `OpalRealFilesTest`.

## [2.11.0] - 2026-11-06

First real OPAL files (OPAL 2024.1, AWA gun smoke test).

### Fixed

- **Real OPAL SDDS could not be read at all.** OPAL writes each namelist
  attribute on its own line (`&column` / `name=s,` / ... / `&end`); the reader
  required one-line namelists, so it found no column names and took the data
  mode for binary. Namelists are now collected across lines (and across
  reads of a growing file). Both synthetic `.stat` samples had used one-line
  namelists, so the earlier tests could not show this.
- **Real lattices were refused:** overlapping elements (field maps of
  solenoids around a gun) are now allowed and recorded; elements must be
  listed by start position.
- **Runs that stop before the last element would always fail validation:**
  new `track_end_s` (OPAL's ZSTOP) is where results must reach.
- **Field maps were not available to OPAL in the run directory:** the
  OPAL-T configuration lists `files`, copied into each run (and hashed in
  run.json); a missing file makes the engine unavailable with its name.
- The run input is `<stem>.in` with the template's suffixes removed
  (`awagun.opal.in` -> `awagun.in`, OPAL then writes `awagun.stat`).

### Added

- **`Sim/opal_import.py`**: an OPAL input and its ElementPositions.txt as a
  beamline description and an OPAL template (positions, types, field maps,
  particle, ZSTOP, chosen REAL variables as settings).
- `beamlines/awagun.*`: the AWA gun imported from the real input.
- Engine version from the file (`OPAL 2024.1 (fb50729) opal-t`).
- `rf_cavity` element type.
- `OpalRealFilesTest` with the real files in `Sim/tests/data/opal_real/`
  (provenance in its README).

## [2.10.0] - 2026-11-06

Phase-space reader review.

### Fixed

- **Particle IDs were converted to floating point**, which changes IDs above
  2**53 (9007199254740993 became ...992). They are now int64 throughout;
  float IDs are accepted only when they are exact integers (with a warning).
- **The HDF5 file was never closed** (h5py). The reader is a context
  manager and is closed as soon as a snapshot is read, also on errors.
- **Momentum units were never checked** against the file. Units now come
  from the file's metadata (dataset `unit`/`units`, or `<name>Unit` on the
  step or file); momenta in eV/c to GeV/c are converted to beta*gamma with
  the particle mass; a declared unit that conflicts with the configuration,
  or components with different units, are refused; undeclared units are
  assumed from the configuration with a warning (`momentum: auto` default).

### Added

- Validation: unique particle IDs; finite step positions and times;
  positions non-decreasing with the step number.
- **Full snapshot export**, separate from the PVA preview:
  `CTRL:SNAP_EXPORT` writes every particle at full precision to
  `run-NNNN/snapshots/stepSSSS.npz` (`SNAP:EXPORT_FILE`, `SNAP:EXPORT_N`,
  SHA-256 in run.json); standalone `python3 -m sim_runner.phasespace`.
- **`Sim/h5inspect.py`**: inspect and validate a phase-space file.
- Reader backends (h5py, h5lite, in-memory for tests); `SNAP:WARNINGS`.
- Tests: every validation rule on constructed data; cleanup; export round
  trip; h5inspect. **`H5hutFixtureTest`** compares the reader with
  independently produced H5hut / OPAL files and expected values from
  `make_h5hut_expected.py` (h5py and numpy only); it reports SKIPPED until a
  fixture is added (none could be produced in the PARAS build environment,
  which has no HDF5 library).

## [2.9.0] - 2026-11-06

`make menuconfig`.

### Added

- **`make menuconfig`** (`tools/menuconfig.py`, Python curses): a terminal
  menu for the build configuration, built from `config/paras.config`
  (options, defaults, sections, help) and `config/components.mk`
  (dependencies, labels), so nothing is listed twice. Unavailable options
  are shown with the reason; deselecting a record deselects its device
  supports (with a message); at least one protocol stays selected; PVA-only
  and Linux-only rules apply; help, search, defaults, save with backup, and a
  prompt before discarding changes. Saves `.config`.
- **`make defconfig [PRESET=...]`**: writes `.config` without the menu.
- **`make check-config`**: validates the configuration in use with the
  Makefile's rules (run after every save).
- `MenuconfigTest`: the rules, every preset round-tripped and compared with
  `make showconfig`, and the curses menu driven through a pseudo-terminal.

### Changed

- Builds use **`.config` when it exists**, otherwise `config/paras.config`
  (unchanged when there is no `.config`); `PARAS_CONFIG=<file>` still
  overrides. `.config` is excluded from release archives; `check-configs`
  names its files explicitly, so a developer's `.config` cannot change it.
- The Linux-only options are a list, `PARAS_LINUX_ONLY_OPTIONS`, read by the
  Makefile and by menuconfig alike.

## [2.8.0] - 2026-11-06

Particle snapshots (review item P2).

### Added

- **Particle snapshots** (`Sim/sim_runner/phasespace.py`): on request
  (`CTRL:SNAP_S`, `CTRL:SNAPSHOT`), the last run's phase-space file is read at
  the dump nearest the requested position, after the engine has exited; RMS
  statistics per plane (sigma, geometric and normalised emittance, alpha,
  beta), a deterministic decimated sample, and 64 x 64 density histograms
  (x-x', y-y', dz-dW) with ranges and the number of particles outside each;
  all of it as the atomic `SNAPSHOT` group PV; recorded in run.json.
- File names, step groups, datasets, attributes and units configurable per
  beamline; h5py when installed, else the bundled read-only `h5lite` reader.
- OPAL-T adapter: `phase_space` configuration (default `{stem}.h5`).
- `PhaseSpaceTest`: Twiss and emittance recovery on generated beams, and the
  synthetic HDF5 fixture (format and mechanics only; see
  `Sim/tests/data/README.md` for its physics caveats); snapshots in
  `ModelRunnerTest`.

## [2.7.0] - 2026-11-05

Simulation runner review: the P0 and P1 items, each reproduced before the fix.

### Changed (visible to clients)

- **A graceful stop ends in the new state Stopped** (MINOR), not Completed;
  its partial result is published with `RES:COMPLETE` = Partial (also in the
  RESULT group as `complete`). An engine that has not stopped after
  `SIM_STOP_TIMEOUT` (30 s) is aborted: Aborted, ERROR_CODE 31.
- **Results are validated before they are published.** Empty results, a
  single row, non-finite values, arrays of different lengths, S decreasing,
  or tracking that ends short of the beamline end make the run Failed
  (ERROR_CODE 40) and nothing is published as a result. (Before: an engine
  that exited 0 without output was reported Completed.)

### Fixed

- **Run directories were reused after a restart, overwriting earlier
  results** (RUN_ID restarts with the IOC). The run ID is now above both the
  IOC's RUN_ID and every existing `run-NNNN`, and the directory is created
  exclusively. Reuse could also publish an old run's data as the new result.
- **Transmission normalisation**: one rule for every adapter, the injected
  count (NPART when the engine input uses `${NPART}`, else the first
  statistics row), with warnings when they disagree; recorded in run.json.
  (Mock used NPART, OPAL-T the first row.)
- **SDDS validation**: SDDS version line required; binary data reported as
  unsupported; row-count lines (`no_row_counts=0`) consumed; string columns;
  malformed lines counted and reported instead of skipped silently; a last
  row written without a newline is read when the engine exits.
- **Monitor PVs are published during tracking**, for each monitor passed.
- **Beamline numbers validated**: finite numbers (not text or booleans),
  min below max, non-zero calibration slope, positive mass and energy.
- **Run metadata**: run.json now records versions, host, user, beamline and
  input hashes, launch command, times, final state, exit code, rows, last s,
  engine version, transmission reference, warnings and the full error.

### Added

- `RunnerUnitTest`: the runner rules without an IOC.

## [2.6.0] - 2026-11-04

Simulation integration, step 2 (first part): the OPAL-T adapter.

### Added

- **OPAL-T adapter** (`Sim/sim_runner/adapters/opal_t.py`), configured per
  beamline: input from the site's OPAL template with `${ELEMENT:PARAM}` and
  `${NPART}` placeholders (unknown placeholders are an error), launch command
  (e.g. under mpirun), statistics file followed while OPAL writes it (Tier 1),
  unit conversion driven by the units each column declares (unknown units:
  quantity withheld and reported), transmission from `numParticles`, graceful
  stop (SIGTERM), abort, failure with OPAL's last message.
- `OpalTAdapterTest` with a synthetic OPAL-T-style `.stat` (provided for
  testing) replayed as a growing file by `tests/fake_opal.py`; an OPAL-T run
  in `ModelRunnerTest`.

### Fixed

- **Statistics files that declare SDDS parameters without values lost their
  first rows** (taken as parameter values). Rows are now recognised as full
  numeric lines; parameter values, including text with spaces, are kept.
- Column attributes are parsed quote-aware (a comma in a description no
  longer splits it).

## [2.5.0] - 2026-11-04

Simulation integration, step 1: the Model Runner and the twin IOC database,
with a mock engine.

### Added

- **`Sim/`** (`Sim/README.md`): the digital-twin simulation side.
  - Beamline description format `paras-beamline/1` (elements, positions,
    parameters with limits, machine PVs and calibrations, diagnostics) with
    validation (order, overlaps, limits); example `beamlines/demo_linac.json`
    (synthetic, LEHIPA-like).
  - `make_sim_db.py`: the twin IOC database: CTRL, STATUS (with an IOC-side
    stale-heartbeat alarm, `HB_AGE`), SET per parameter, RES arrays along s,
    the atomic `RESULT` group PV, LIN and MON records; `--machine-sim` for a
    test machine.
  - `sim_runner`: the Model Runner, an EPICS client (pyepics or the PARAS
    Python client): run lifecycle with the command handshake, validation,
    follow-machine (readbacks through calibrations) and what-if settings,
    Tier 1 following of SDDS statistics files, unit conversion to the result
    contract, throttled live publishing, atomic final result, monitor values,
    per-run archive.
  - Adapter contract and a mock engine driven exactly as a batch code.
  - `ModelRunnerTest` (`make test-sim`): every lifecycle path against a PARAS
    IOC, including stop, abort, engine failure and the heartbeat alarm.

### Fixed

- **mbbi and mbbiDirect accept puts** to VAL, as EPICS allows for input
  records (they refused them).

## [2.4.0] - 2026-11-04

PARAS client core, with a Channel Access provider.

### Added

- **Client core** (`Client/ParasClient.h`): a Channel Access client for any
  C++ application, without Qt or EPICS base, on the PARAS OSAL. Name search
  (EPICS_CA_ADDR_LIST, EPICS_CA_AUTO_ADDR_LIST, EPICS_CA_SERVER_PORT,
  EPICS_CA_MAX_SEARCH_PERIOD), one circuit per server, get, put with and
  without completion callback, monitors with DBE masks, display and control
  metadata (units, precision, limits, enum states), alarm and time stamp
  (POSIX epoch) on every reading; ECHO keep-alive and EPICS_CA_CONN_TMO;
  channels reconnect by themselves after a server restart, with their
  monitors. Values: numbers, strings, enum states, arrays.
- `CADbr::decodeDbr()`: client decoding of all 37 readable DBR types (the
  inverse of the server's encoder, tested by round trip).
- OSAL `ITcpSocket::connect()` (Linux and RTEMS; other OSes report not
  supported until implemented).
- **Tests:** `ClientCATest` (against a PARAS CA server, including a server
  restart); DBR round-trip checks in `CADbrTest`.

### Fixed

- **ao, longout and longin raise value alarms** (HIHI, HIGH, LOW, LOLO with
  their severities and HYST), as in EPICS. Their limits were read and
  reported but never evaluated (since 1.0.0). Found by the client test: an
  ao driven to 8 with HIGH 7.5 stayed NO_ALARM.
- `TimeStampTest` could fail just after a second boundary: it compared the
  OSAL clock with `std::time()`, which may use a coarse, lagging clock. It
  now uses the same precise clock.

## [2.3.1] - 2026-11-04

Database input validation. Found by code review; each case was reproduced
before the fix.

### Fixed

- **A bad number in a database aborted the IOC.** `std::stod`/`std::stoi`
  exceptions escaped `PVRecordFactory::create()` (for example `VAL "abc"` on
  an ai, `PREC "99999999999"`, `int32 "x1"` in a structure), and
  `std::terminate` ended the IOC at load. Every numeric field is now parsed
  with a checked conversion (decimal or 0x hex, full text, range checked);
  a bad value fails that record's load with the record, field and text in
  the message. `create()` is also an exception boundary for anything else.
- **Generic structure records: schema validation before any field is
  built.** Field paths must follow `name[index].name...` (a closed numeric
  index, no index on the last segment); a name may not be both a leaf and a
  structure (`position` and `position.x` aborted the IOC), nor both a
  structure array and a plain structure (`p[0].x` and `p.y`); every element
  of a structure array must give a leaf the same type (`p[0].x` double and
  `p[1].x` int32 were silently merged).
- **Booleans** accept only 1/0, true/false, yes/no, on/off (any case);
  anything else (e.g. `ture`) is an error instead of false.
- **Array literals** (`double[]`, `string[]`): comma-separated items,
  blanks around items ignored; an item in double quotes may contain commas
  and `\"`; unbalanced quotes are an error. Previously every comma split.
- **`PVDatabase::withRecords()`** releases its locks through a guard, so a
  callback that throws no longer leaves its records locked (2.3.0).

### Changed

- The group PV refresh is called explicitly where a record posts
  (`PARASIOC::afterPost()`: group PVs, then CP links) instead of from
  inside `notifyCp()`. Same behaviour, clearer code.
- A `structureArray` record (a fixed test schema) logs a warning naming
  any typed fields it ignores, pointing to `structure` records for user
  schemas.
- New test `RecordFactoryValidationTest`.

## [2.3.0] - 2026-11-03

Group PVs.

### Added

- **Group PVs** (`docs/GROUP_PV.md`): one PVA structure assembled from
  several records, defined with QSRV's `info(Q:group, {...})` in the member
  records. Field options `+type` (plain, scalar, meta), `+trigger`,
  `+putorder`, `+channel` (VAL); group options `+id`, `+atomic` (consistent
  snapshot: members read with their locks held together, taken in sorted
  order). Members keep all their own record behaviour and channels; a PVA
  put to the group writes the members with `+putorder`. Example: the LLRF
  cavity tree in `tests/group_llrf.db`.
- **Database files:** `info(name, value)` in records, including inline JSON
  values over several lines.
- `PVDatabase::withRecords()`: several records locked together in a fixed
  order; `IOC/Json.h`: a relaxed JSON reader.
- **Tests:** group checks in `CAPVAEndToEndTest`; JSON checks in
  `CalcEngineTest`; `tools/pva_client.py` `put_path()` for nested fields.

## [2.2.1] - 2026-11-03

### Fixed

- **PVA alarm status.** `alarm.status` held the EPICS alarm condition number
  (HIHI 3, STATE 7, LINK 14, ...), but in pvAccess it is the NTScalar alarm
  status (0 NONE, 1 DEVICE, 2 DRIVER, 3 RECORD, ...), so clients showed
  e.g. `MAJOR CLIENT STATE` for an mbbi state alarm, or an out-of-range
  status for LINK. It now follows QSRV (EPICS 7 softIocPVA): DEVICE for
  READ, WRITE, HIHI, HIGH, LOLO, LOW, STATE, COS, HWLIMIT; DRIVER for COMM,
  TIMEOUT, UDF; RECORD for CALC, SCAN, LINK, SOFT, BAD_SUB; UNDEFINED for
  the rest (`RecordSupport/AlarmStatus.h`). The condition stays in
  `alarm.message`; CA clients (STAT) are unchanged. Value alarms had this
  since 1.0.0; STATE, COS, CALC and LINK since 2.1.0/2.2.0.

## [2.2.0] - 2026-11-02

Database links and the calc, calcout, fanout, dfanout and seq records.

### Added

- **Database links** between records, as in EPICS: input links (INP, INPA..INPL,
  DOL, DOLn, SELL), output links (OUT, OUTA..OUTP, seq LNKn) and processing
  links (fanout LNKn), to any field (`REC.FIELD`, VAL by default), with the
  options `PP`/`NPP`, `CP`/`CPP`, `MS`/`NMS`. A PP input link processes a
  Passive target first; a PP output link writes and processes it; a link
  to `.PROC` processes the target. A CP link processes the record when its
  source posts a value or alarm event. An MS link carries the source's
  severity (LINK alarm); an unresolved or unreadable input link raises an
  INVALID LINK alarm. Output records with `OMSL closed_loop` take VAL from
  DOL. Constant links (`INPA "5"`) initialize their field.
- **Record types**: `calc` and `calcout` (CALC over A..L with EPICS
  expression syntax: precedence, `?:`, `&& || !`, `& | XOR ~ << >> >>>`,
  `= == != #`, `:=` and `;`, ABS SQRT EXP LN LOG MIN MAX NINT FLOOR CEIL,
  trigonometric functions and more; calcout `OOPT`, `DOPT`, `OCAL`, `ODLY`),
  `fanout` (`SELM` All/Specified/Mask, `SELN`, `SELL`, `LNK0`..`LNKF`),
  `dfanout` (`OUTA`..`OUTP`) and `seq` (`DOL0`..`DOLF`, `DO0`..`DOF`,
  `LNK0`..`LNKF`, `DLY0`..`DLYF`), with "Soft Channel" device support.
- **IOC worker task** for CP processing and delayed seq/calcout outputs
  (started with the scanner).
- **CA field channels**: `.PROC` (writing processes the record), calc
  `.CALC .A`..`.L .INPA`..`.INPL` (A..L writable; writing processes the
  record), calcout `.OCAL .OOPT .DOPT .OVAL .PVAL .ODLY`, fanout/dfanout/seq
  `.SELN` (writable) `.SELM .SELL`, seq `.DOn .DLYn .DOLn .LNKn`, dfanout
  `.OUTA`..`.OUTP`, `.INP`, `.OUT`, `.DOL`, `.OMSL` as text.
- **Tests**: `CalcEngineTest` (including the Danfysik SYS8X00 template
  expressions); link and record checks in `CAEndToEndTest` and
  `CAPVAEndToEndTest`.

### Changed

- A client put to a record with input links reads them first (a calc
  recomputes from fresh inputs; with OMSL closed_loop DOL overrides the
  value written), as an EPICS put-and-process does.
- An INP or OUT database link no longer stops the database from loading:
  Soft Channel and Raw Soft Channel inputs read it, outputs write it.

### Fixed

- CA server: a client that disconnected while its circuit was still
  starting could have its tasks joined by the reaper during start-up (a
  data race found by ThreadSanitizer; since 2.0.0). Circuits are now reaped
  only after start-up has finished.

### Known limitations

- Records are locked one at a time: a record and the targets of its links
  are not updated atomically together (EPICS lock sets).
- Links to records in other IOCs (Channel Access links) are not supported;
  a link to a record not in this IOC stays unconnected.
- No asynchronous record completion (PACT).

## [2.1.0] - 2026-11-02

Record conversions and multi-bit binary records.

### Added

- **ai/ao conversions** as in EPICS: `LINR` (NO CONVERSION, SLOPE, LINEAR),
  `ESLO`/`EOFF`, `ASLO`/`AOFF`, `ROFF`. An ai whose device delivers a raw
  value converts `VAL = ((RVAL+ROFF)*ASLO+AOFF)*ESLO+EOFF`; an ao computes
  `RVAL` from the value written. LINEAR uses ESLO/EOFF as given (no device
  raw range for EGUF/EGUL); breakpoint tables are not supported.
- **Record types** `mbbi`, `mbbo` (16 states `ZRST`..`FFST`, values `ZRVL`..`FFVL`,
  severities `ZRSV`..`FFSV`, `UNSV`, `COSV`, `NOBT`, `MASK`, `SHFT`; NTEnum over
  PVA, DBF_ENUM over CA) and `mbbiDirect`, `mbboDirect` (integer value, bits
  `B0`..`B1F`).
- **Device support** "Raw Soft Channel" for ai, ao, mbbi, mbbo, mbbiDirect,
  mbboDirect, and "Soft Channel" for the four mbb record types. Constant
  raw inputs may be hexadecimal (`0x30`).
- **Record field store** (`PVRecord::fields`, `PVA/RecordFields.h`): every
  database field of a record, and fields record support keeps (RVAL), for
  record support and CA field channels.
- **CA field channels**: `.RVAL .ROFF .ESLO .EOFF .ASLO .AOFF .LINR` (ai/ao),
  `.ZRST`..`.FFST .ZRVL`..`.FFVL .ZRSV`..`.FFSV .UNSV .COSV .NOBT .MASK .SHFT`
  (mbb records), `.B0`..`.B1F` (mbbiDirect, mbboDirect; writable on
  mbboDirect).
- **Device-support API**: `read()` may return `kDeviceReadRaw` to hand the
  record a raw value in RVAL (EPICS read_ai returning 0).
- **Tests**: `RecordConvertTest`; conversion and mbb checks in
  `CAEndToEndTest` and `CAPVAEndToEndTest`.

### Changed

- **ao and longout clamp the value written to DRVL..DRVH** when DRVH > DRVL,
  as EPICS does (previously the limits were only reported). A put above
  DRVH now stores DRVH.
- A PVA or CA put to an enum record accepts state indices 0..15 for
  mbbi/mbbo (bi/bo still exactly 0 or 1).

## [2.0.0] - 2026-11-02

Channel Access, protocol selection, and EPICS monitor semantics for every
protocol. Major version because PVA monitor behaviour changed (see
**Changed**).

### Added

- **Channel Access server** (`CA/`): CA protocol 4.13 as served by EPICS Base
  RSRV, for EPICS 7 clients (`caget`, `caput`, `camonitor`, `cainfo`, pyepics,
  Phoebus, QEFramework). UDP name search and beacons; TCP circuits with
  get, put, put-callback (`caput -c`), monitors with DBE masks, dynamic
  array sizes, extended headers, all readable DBR types, and error
  replies matching RSRV. Field channels (`REC.DESC`, `.EGU`, `.PREC`,
  `.HOPR`/`.LOPR`, `.DRVH`/`.DRVL`, `.HIHI`...`.LLSV`, `.HYST`, `.SEVR`,
  `.STAT`, `.NAME`, `.RTYP`, `.DTYP`, `.ZNAM`/`.ONAM`, `.NELM`/`.NORD`).
- **Protocol selection** at build time: PVA only (default), CA only
  (`config/ca.config`), or both (`config/ca_pva.config`).
- **Applications**: `CAServerDemo` (CA only) and `CAPVAServerDemo` (one IOC
  served over CA and PVA), with start-up for Linux, FreeRTOS, uC/OS-III and
  RTEMS.
- **Monitor fan-out** (`Core/MonitorFanout`): one source of monitor events
  for every protocol server in an image.
- **EPICS monitor semantics** (`IOC/MonitorDeadband.h`): `DBE_VALUE` past
  MDEL, `DBE_LOG` past ADEL, `DBE_ALARM` on STAT/SEVR changes, for scan,
  forward-link and put processing.
- **Record types**: `stringin` and `stringout` with Soft Channel device
  support (a constant INP sets a stringin's VAL).
- **Display, control and alarm limits**: HOPR/LOPR, DRVH/DRVL (ao,
  longout), and longin/longout alarm limits and severities are read from
  the database.
- **IOC shell**: `casr [level]` (CA clients and channels) and `catrace 0|1`
  (time-stamped trace of searches and connections).
- **Build**: `make version`, `make dist` (PARAS-<version>.tar.gz),
  `make print-ca-sources` (source list for IDE projects such as Vitis),
  `check-configs` covers the CA-only and CA+PVA configurations.
- **Tests**: `CAWireTest`, `CADbrTest` (all DBR layouts checked against the
  `db_access.h` structs), `RecordLimitsTest`, `MonitorDeadbandTest`,
  `CAEndToEndTest` and `CAPVAEndToEndTest` (EPICS 7 softIoc values as
  reference; `--target` mode for RTOS and boards); `tools/ca_client.py` and
  `tools/pva_client.py` test clients.
- **Docs**: `docs/CA_SERVER.md`, `docs/CA_RTOS_TEST.md`,
  `docs/MONITOR_EVENTS.md`, `docs/RELEASING.md`, this changelog.

### Changed

- **PVA monitors follow EPICS/QSRV semantics** (behaviour change for PVA
  clients). A record processed with an unchanged value (MDEL 0) no longer
  updates PVA monitors, nor does a PVA put of the value a record already
  has; set `MDEL -1` where an update on every processing is wanted. PVA
  forwards `DBE_VALUE | DBE_ALARM` events (QSRV's default). Puts from CA
  reach PVA monitors and vice versa. `PVAConnection::setPublishOwnPuts()`
  keeps the old put publishing for code using `PVAConnection` directly.
- **A record without DTYP uses "Soft Channel"**, as in EPICS (was an
  error).
- **Structure, structure-array and NTNDArray records are PVA-only**: their
  record and device-support components need `PARAS_PROTO_PVA=y`; in a
  CA+PVA image CA does not serve them.
- The PVA/ directory is built as two parts: the record data model (always)
  and the pvAccess transport (with `PARAS_PROTO_PVA=y`). A PVA-only build
  links the same objects as before.
- The shell's `version` command prints the PARAS version and the
  protocols built in.
- `IocDatabaseTest`, `TimeStampTest`, `ValueAlarmTest` load the DBD from
  the build directory in use (`PARAS_DEFAULT_DBD`), not `build/LINUX`.

### Fixed

- FreeRTOS: the UDP bind address is configurable
  (`PARAS_FREERTOS_UDP_BIND_ADDRESS`, default unchanged `10.0.2.15`); a board
  needs `"0.0.0.0"` to receive broadcast name searches (PVA and CA).

### Known limitations

- No asynchronous record completion (PACT) (2.0.0; links added in 2.2.0).
- CA: no access security; field channels are read-only.

## [1.0.0]

Baseline: the PARAS tree before the Channel Access work (PVA server,
PARAS IOC with ai, ao, bi, bo, longin, longout, waveform, structure,
structureArray, ndarray and irqin records; Linux, FreeRTOS, uC/OS-III and
RTEMS). Development snapshots delivered between 1.0.0 and 2.0.0 (archives
named `PARAS-main_CA.tar.gz` and phase patches) are superseded by 2.0.0.
