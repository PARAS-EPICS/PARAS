# RFControl on ParasQt

The LINAC RF control application (`LINAC_RFCONTROL/RFControl`), moved from
QEFramework + EPICS Base CA to the PARAS native client through ParasQt. Its
widgets, layouts, colours, images, fonts and configuration files are the
original ones; only the parts that talked to EPICS were replaced.

```
RFControl (this app: main, MainWindow, resources, config/)
  └─ ParasQtLinac   (ParasQt/Linac: the LINAC widgets, original class names)
       └─ ParasQtCore (ParasPVManager, ParasAnalogSlider, ...)
            └─ PARAS client (libParasClient.a): PVA or CA
```

## What replaced QEFramework

| QE version | ParasQt version | Where |
|---|---|---|
| `QEString` inside `PvMonitor` | `PvMonitor` on `ParasPVManager::shared()`, same API and signals | `Linac/pvmonitor.*` |
| `QEAnalogSlider` in `AnalogControlWidget` | `ParasAnalogSlider`: same calls (`setVariableNameProperty`, `setReadbackNameProperty`, `setAutoScale`, `setContinuousWrite`, `setMajor/MinorInterval`, `setValue`, `getValue`, `writeNow`), same layout (texts, slider, axis with ticks, readback marker) | `Widgets/ParasAnalogSlider.*` |
| hidden `QECheckBox` in `DigitalOut` | writes through `ParasPVManager` | `Linac/DigitalOut/digitalout.cpp` |
| `QEString::writeData` in `DigitalOutButton` | writes through `ParasPVManager` | `Linac/DigitalOut/digitaloutbutton.cpp` |
| `QEAnalogSlider` x2, `QEStripChart`, `ECircularGauge`, `ELinearGauge` in `mainwindow.ui` | removed: `MainWindow` replaced the central widget, so they were never shown | `mainwindow.ui` |
| `-lQEFramework -lca -lCom`, `QE_FRAMEWORK`, `EPICS_BASE` | `ParasQtLinac`, `ParasQtCore`, `libParasClient.a` | `RFControl.pro` |

`ParasPVManager` now keeps each PV's display metadata (EGU, PREC, LOPR/HOPR,
DRVL/DRVH, enum strings), which `PvMonitor` and the slider need: checked on a
PARAS 4.7.0 IOC over both PVA and CA.

`PvMonitor`'s text is formatted the way QEString did by default: an enum
shows its state text (`ON`, `OFF`), a number shows the PV's precision and
` EGU`. The 10-decimals rule for a display low limit below 0.001 is kept.

## Behaviour changes (agreed)

1. **Normal DO buttons write.** In the QE version only reverse and
   press-release buttons wrote; the normal buttons' click connection was
   commented out, so clicking them did nothing. Now every DO button writes:
   on-off buttons write the opposite of the PV's present state (what the
   hidden QECheckBox did); press-release buttons write on press and write
   back on release. Buttons stay disabled with `DISPLAY_TYPE=VIEW`.
2. **The table binds its PVs.** `MainWindow` never called
   `table->setupPages()` (commented out), so the table showed only headers.
3. **DO-1 and DO-2 get their own buttons.** `TableWidget::setupPage` passed
   column 9 for all three DO columns, so DO-1/DO-2 PVs replaced the DO-0
   button.
4. **Configuration files are only read.** `readTableDatabase()` wrote
   `TABLE_<n>_ROW_0_COL_3=root:ai1` into the table database on every start.
   Your `config/Database/TableDataBase.ini` already contains it for tables 0
   and 1 (row 0, column 3): with the table now bound, those cells monitor
   `root:ai1`. Put the intended PVs back there. (Columns 12-15 hold 240 more
   `root:ai1` entries; the table only reads columns 0-11.)
5. **Table database path.** It was compiled in as
   `/home/radhika/EPICS/QT/LINAC_RFCONTROL/RFControl/Database/TableDataBase.ini`.
   Now: `TABLE_ENTRY_DATABASE_FILE_NAME` from `Settings.ini` if that file
   exists, otherwise `<config dir>/Database/TableDataBase.ini`.

6. **Layout fills the screen.** The table was fixed at 72% of the screen
   width (`MainWindow`) and at 1382 x 800 pixels (`TableWidget`, compiled in),
   leaving empty bands beside it; the window was fixed at the full screen
   size, so the second slider row went under the taskbar. Now the window opens
   maximized on the available area, the table takes the full width (equal
   column widths, as before) and the height the sliders leave, and the column
   icons sit over their columns.

## Safety guards added

- `ParasAnalogSlider` neither moves nor writes until the setpoint PV has
  delivered its value, and needs a fresh value after a reconnect. The QE
  slider could step from its initial 0 if a key or the continuous `>>` timer
  fired before connection.
- DO buttons write nothing before their PV has a value.
- `DigitalOutButton(pv, id, parent)` called `setVariableNameProperty()`
  before creating its dialog and crashed; fixed (the app uses the other
  constructor).

## Build and run

RFControl is part of the paras-apps package (see its README.md).

```bash
mkdir -p build && cd build                       # in the paras-apps package
qmake ../paras-apps.pro && make -j"$(nproc)"      # PARAS: configure/RELEASE.pri

# as before: the first argument is the configuration directory
../bin/RFControl ../Apps/RFControl/config
```

PV names without a prefix use the PARAS client's default protocol; prefix a
name with `pva://` or `ca://` in the CSV / table database to choose. A PV
served over CA only needs a client built with CA.

## Configuration

`config/` holds the original files: `Settings.ini`, `Ao Channel Settings.csv`
(slider channels), `Do Channel Settings.csv` (DO button types),
`Ai Channel Settings.csv`, `Dout Button Settings.csv`,
`Database/TableDataBase.ini` (table cells). Paths inside `Settings.ini` still
point at `/home/arindam/...`; only `TABLE_ENTRY_DATABASE_FILE_NAME` is used,
with the fallback above.

## Verification status

The new and changed sources were syntax-checked against stub Qt headers and
the PARAS 4.7.0 client headers (this checks the C++, not the Qt calls: it
caught one string-literal error, fixed). They have **not** been compiled with
Qt or run: build them, then compare the screens with the QE version before
using them on the RF system. The PV metadata and the enum write path were
checked on a PARAS 4.7.0 IOC over PVA and CA.
