<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# ParasQtBinding 1.2.0 — PARAS native-client Qt binding

This is an update of the supplied `ParasQt` source tree. It retains the existing
`ParasPVManager`, `ParasPVBinding`, `ParasPVLabel` and `ParasPVLineEdit` APIs and
adds `ParasMultiKeyWidget` to the same `ParasQtCore` library.

## 1. Architecture

```text
Qt application / operator panel
        |
        +-- ParasPVLabel
        +-- ParasPVLineEdit
        +-- ParasMultiKeyWidget
                 |
          ParasPVBinding / ParasPVManager
                 |
          PARAS native Client API
                 |
             PVA or CA
                 |
              PARAS IOC
```

The MultiKey widget does not create a separate PVXS or EPICS client. It registers
its PVs with the existing `ParasPVManager` and uses `writePV()` for puts. Monitor,
connection, alarm and write-completion notifications continue through the
manager's Qt signals.

## 2. Package contents

- `Core/ParasPVManager.*` — shared native-client context and PV registry
- `Core/ParasPVBinding.*` — QObject-level PV binding
- `Widgets/ParasPVLabel.*` — monitor display
- `Widgets/ParasPVLineEdit.*` — numeric write editor
- `Widgets/ParasMultiKeyWidget.*` — two-axis keyboard jog widget
- `Examples/PVBindingDemo` — existing binding demonstration
- `Examples/MultiKeyDemo` — MultiKey example
- `Apps/SteererPanel` — operator panel for two PSC232 steerers (X/Y): readbacks,
  typed setpoints, output on/off and armed two-key steering; see its README
- `Widgets/ParasAnalogSlider.*` — analog setpoint slider (QEAnalogSlider replacement)
- `Linac/` — `ParasQtLinac`: the LINAC control widgets from LINAC_RFCONTROL
  (AnalogControl panel/window/widget, rate selector, precise and continuous
  controls, selection bar, tables, DO/DI widgets, PvMonitor) on the PARAS client
- `Apps/RFControl` — the LINAC RF control application on ParasQt; see its README
- `Apps/TIFRLinac` — LINAC Master Control Station (resonator bar, cavity table with
  DI rows LOCK/CARD under the analog rows and DO rows as OFF/CW radios, LPHS sliders,
  pulse tuner), configured by `tifrlinac.ini`; includes a simulation DB generator
- `Apps/RunManager` — the RunManager console (paras-sequencer seqApp): operational
  strip, subsystem machines with their commands, the run as a tree with a
  debugger (Start, Pause, Step, Skip, Breakpoint, Run from here, Stop), run
  queue and results, over Secure PVA; see its README. `ParasPVManager` gained
  `writePVText()` (string puts, with the server's refusal message) and
  `securityDescription()`, and reports empty arrays as empty lists
- `Apps/LlrfPanel` — operator panel for one LLRF cavity (the App development
  tutorial's llrf IOC): read-backs, setpoints, Run/Stop, the amplitude waveform; see its README
- `Apps/LlrfControl` — LLRF control for RFQ, SB, DTL1&2 and DTL3&4 on the LLRF board
  records (`llrf_lehipa_*.db`, `$(P)$(R)<name>`): the CSS LLRF panel's fields as a table
  with one column per station (setpoints show their `_RBV`), Forward/Reflected/Pickup
  graphs from the SRAM channels with their source menus, and RFControl's slider windows
  (Linac `AnalogControlWindow`) for the phase rotators; a Linux soft IOC running the site
  db files on simulated boards in `demo/`; see its README
- `configure/` — `RELEASE.pri` (where PARAS is), `CONFIG.pri`, `LIB.pri`, `APP.pri`: every
  library and program links the PARAS client from `$PARAS/lib/LINUX` (paras-apps 1.0.0)
- `build/` is not shipped: generated object files and executables would be
  stale. (The 1.1.0 archive did contain a `build/qt5` tree; delete it.)

## 2a. PARAS branding (built into the library)

Every application linked with `libParasQtCore` shows the PARAS identity; the
application does not call anything:

- the PARAS icon is the application icon (all windows, dialogs, taskbar,
  Alt-Tab);
- every `QMainWindow` gets the PARAS badge (tile + "PARAS") at the right end
  of its status bar.

Application code cannot replace or remove it: `setWindowIcon()` on the
application or a window is put back to the PARAS icon, and a badge (or the
status bar / toolbar holding it) that is hidden or deleted comes back. An
application may choose where the badge goes by placing
`ParasBranding::createBadge(parent, height)` itself, e.g. in a toolbar (as
TIFRLinac does); then no second badge is added. Images:
`Core/images/`, resource prefix `:/parasqt/`. Code: `Core/ParasBranding.*`.

### Licences

A click on the PARAS badge opens the licence dialog
(`ParasBranding::showLicences(parent)`; TIFRLinac and LEHIPA also have it in
their menus): the PARAS licence (built into `libParasQtCore`), and the
third-party notices and Qt's LGPL-3.0 with the Qt version in use. The
third-party texts are not in PARAS: the dialog reads them from
paras-thirdparty, found in `$PARAS_THIRDPARTY`, in `notices/` next to the
program (or one folder up), in `../share/doc/paras-thirdparty`, or where it
was when ParasQt was built (docs/THIRD_PARTY.md).

ParasQt uses open-source Qt under the LGPL-3.0, so when you give a ParasQt
program to someone outside your organisation:

- link Qt **dynamically** (the qmake default) and ship the Qt libraries as
  separate files, so that they can be replaced;
- ship a `notices/` folder next to the program with PARAS's `LICENSE` and
  `COPYRIGHT` and paras-thirdparty's notices
  (`make -C paras-thirdparty notices OUT=<program dir>/notices`);
- use only the Qt modules ParasQt uses now (core, gui, widgets); GPL-only
  modules such as Qt Charts are refused by `make check-licenses`;
- if you change Qt itself, publish those changes.

## 3. MultiKey behaviour

Default key assignments:

| Key | Action |
|---|---|
| `Z` | Decrease X |
| `X` | Increase X |
| `.` | Decrease Y |
| `/` | Increase Y |

The widget provides configurable step sizes, limits, units, display precision,
40 ms default coalescing and 200 ms default repeat. It ignores operating-system
key auto-repeat and runs its own repeat timer. Opposing directions cancel. Keys
are cleared when the application/window loses activation or a configured PV
disconnects. Key handling is restricted to the supplied event-target window and
is suppressed while an editable text field has focus.

Movement is inhibited until both readback monitors have supplied numeric values
and all configured PVs are connected. A separate target accumulator is kept
from monitor readbacks so delayed monitor updates do not reverse a held-key jog.
Only the latest pending target is retained while writes are in flight; this
avoids unbounded write queues on slow serial adapters.

**Important:** X and Y are separate scalar puts through the same native client.
They are coordinated by the widget but are not an atomic group update. PARAS
4.7.0 provides the server and client side for one request: a group PV over the
two setpoints (`info(Q:group)`, see `Demo/KeypadSteering` in PARAS) and
`Channel::putFields()`. This widget does not use them yet.

Since 1.2.0 the widget also:

- ends a key on its release even when focus moved into a text field while the
  key was held (before, the jog ran on with no key down), and stops a jog
  when a steering key is typed into a field;
- takes the jog base from the readback whenever it is idle, so a setpoint
  changed elsewhere (a line edit, another panel, the IOC's DRVH clamp) is not
  overwritten by the widget's old target on the next press;
- refuses to move an axis whose setpoint is outside `[min, max]` (before,
  the first press jumped it to the limit), and no longer clamps the axis
  that is not moving;
- stops jogging when a put has not completed after `writeTimeoutMs`
  (default 3000 ms);
- needs a fresh readback after a reconnect;
- starts from the current state when its PVs were already registered by
  another widget on the same `ParasPVManager` (new `isConnected()` and
  `lastValue()`); before, it waited for a change that might never come.
- `setSteps()` changes the jog step at run time, and a disabled widget
  (`setEnabled(false)`) ignores the keys: an "arm steering" switch.

`ParasPVBinding` (and so `ParasPVLabel` / `ParasPVLineEdit`) likewise reports
the current connection and value when its PV was already registered.

`ParasPVManager` also keeps each PV's display metadata (`units()`,
`precision()`, `displayLow/High()`, `controlLow/High()`, `enumStrings()`,
`valueText()`, signal `pvDisplayChanged`) and offers one application-wide
instance, `ParasPVManager::shared()`.

## 4. Build

Since PARAS 5.7.0, ParasQt and the applications are the separate package
**paras-apps**: build and deploy them as its `README.md` describes. The
libraries are built into `lib/` (`libParasQtCore.a`, `libParasQtLinac.a`),
the programs into `bin/`, and every program links the PARAS client library
of the PARAS named in `configure/RELEASE.pri` (at least PARAS 5.6.4). qmake
stops with a message if that PARAS has no client library or is too old.

Rebuild paras-apps after updating PARAS: a client library from another PARAS
version links without error but can call the wrong functions at run time.

## 5. MultiKey PV configuration

### Delta PSC232 steerer IOC

For two independent steerer axes, use the actual IOC prefixes loaded for each
axis. The DB/proto material supplied for this integration defines `SetI_con`,
`i_rd_Set` and `Measure_I` records. Example configuration:

```cpp
cfg.xCommandPV  = "<X_PREFIX>:SetI_con";
cfg.yCommandPV  = "<Y_PREFIX>:SetI_con";
cfg.xReadbackPV = "<X_PREFIX>:SetI_con";
cfg.yReadbackPV = "<Y_PREFIX>:SetI_con";
```

`SetI_con` is the command/target PV and is initialized by the IOC's startup
sequence from the set-current read path. `i_rd_Set` is the hardware set-current
readback; `Measure_I` is the measured current. Do not use `Measure_I` as the
jog base because it is measured output current, not the requested target.

**Scaling check required:** the supplied DB uses stream device support, linear
conversion and an `ASLO` value of 6553.6; the record's `EGU` text is `BIT`, while
the protocol command is expressed in amperes. Confirm the live `VAL`, `RVAL`,
monitor units and actual device response for your IOC before using the example
step and limits with a powered supply. IOC record limits and hardware
interlocks remain authoritative.

### SYS-9100 magnet IOC

**Do not jog `I_CSET` on the hardware IOC.** In the supplied `sys9100.db`,
`I_CSET` starts at 0 when the IOC boots, while the supply keeps running at its
own setpoint. `SetI_con` is the record the IOC's startup sequence fills from
the supply (`SendI_con` reads `DA 0`). Tested on PARAS with the Danfysik
simulator: a supply at 33 A gave `SetI_con` = 33000 and `I_CSET` = 0. A widget
stepping from `I_CSET` would command 0.1 A on the first press, from 33 A.

Use `SetI_con` as command and readback, in its units (mA, the `DA 0` value):

```cpp
cfg.xCommandPV  = "<X_PREFIX>:SetI_con";
cfg.yCommandPV  = "<Y_PREFIX>:SetI_con";
cfg.xReadbackPV = "<X_PREFIX>:SetI_con";
cfg.yReadbackPV = "<Y_PREFIX>:SetI_con";
cfg.stepX = 100;  cfg.stepY = 100;          // mA (0.1 A)
cfg.minX = 0;     cfg.maxX = 100000;        // mA; the real supply/coil range
cfg.minY = 0;     cfg.maxY = 100000;
cfg.xUnit = "mA"; cfg.yUnit = "mA";
```

Use `I_RD` separately for measured-current display. `I_RSET` references
`i_rset_raw`, which the supplied DB does not define, so do not use `I_RSET`.

On the soft IOC (`sys9100_soft.db`) there is no supply and `I_CSET` is the
only command that drives `I_RD`, so there the `I_CSET` configuration is fine;
it is not the configuration for the hardware IOC.

### Example source

`Examples/MultiKeyDemo/main.cpp` is configured as a Delta PSC232 example with
placeholder prefixes `USER_X` and `USER_Y`. Replace them with the actual loaded
IOC prefixes. For a SYS-9100 hardware IOC, change the four PV assignments,
step, limits and units to the `SetI_con` example above.

## 6. PVA / CA selection

The widget is protocol-neutral and follows the provider selected by the native
PARAS client. The PARAS 4.5.0 generated configuration previously supplied for
this workstation reported:

```c
#define PARAS_PROTO_PVA 1
#define PARAS_PROTO_CA 0
```

Therefore that particular build is PVA-enabled and CA-disabled. The presence of
CA-related source files or a protocol-neutral Qt widget does not enable CA; the
native client must be built with CA support before CA can be tested.

## 7. Safe test sequence

1. Start a soft IOC or test IOC with numeric command and readback PVs.
2. Run `PVBindingDemo` and verify monitor updates and a numeric write.
3. Run `MultiKeyDemo` with test PVs and verify initial connection/readback gating.
4. Verify Z/X and period/slash movement, bounds, simultaneous axes, opposing
   keys, text-entry protection, window deactivation and IOC disconnect/reconnect.
5. Confirm write-completion failures stop jogging.
6. Only after the IOC scaling, engineering units, limits and interlocks are
   checked should the widget be connected to a powered magnet supply.

## 8. Verification status and known boundaries

The supplied source was inspected and the MultiKey code was integrated against
the actual `ParasPVManager` declarations and signal signatures in this archive.
The qmake project files were updated so the new widget is part of `ParasQtCore`
and a separate demo target is built after the core library.

1.2.0: the changed sources were syntax-checked against stub Qt headers and
the PARAS 4.7.0 client headers; they have not been compiled with Qt or run.

This packaging environment did not have Qt/qmake installed, and the original
PARAS source root (including `Client/ParasClient.h` and generated headers) was
not included in `ParasQt.tar.gz`. Consequently, a fresh compile/link and live
IOC test could not be performed here. Build and runtime verification must be
completed in the user's PARAS 4.5.0 Linux Mint environment using the commands
above.
