# LEHIPA — Operator Console on ParasQt

The LEHIPA operator console ("LEHIPA Operator Console-Control Mode, Instance
Number -n") rebuilt on the PARAS native client (PVA / CA). QEFramework is not
used. It reuses the LINAC widgets in `ParasQtLinac` (table, DO buttons,
selection bars, analog control sliders) and adds the parts the RFControl port
did not have: meter panels, the LTS tab, the Vacuum Graph and the console
menus.

```
 Page:[0]  File  Setting  Help  About  Page  User  Option
 ┌[Table]─[Vacuum Graph]──────────────────────────────────────────────────────────┐
 │ #  Name      AO-0    AO-1    AI-0    AI-1   AI-2 DI-0 DI-1 DI-2  DO-0   DO-1  │ (A)LEBTSol1 (R) │ (A)LEBTSol1 (R) │
 │ 1  LEBTSol   67.00 A 103.37A 67.00 A 103.37A      On   On        ●PS ON ●PS ON │   67 A          │   67 A          │
 │ 3  MS1       0.27 A  0.003 A 0.27 A  0.003 A      On   On        ●On    ●On    │  [ dial meter ] │  [ dial meter ] │
 │ ...                                                                            │  × 4            │  × 4            │
 │ ┌[Sliders]─[LTS]──────────────────────────────────────────────────────────────┐ │
 │ │ BendingMag : 141.60 / 141.600 A │ ECR Coil2 : ...      │ Solenoid-1 : ...  │ │
 │ │ MSY-1 : ...                     │ ECR Coil1 : ...      │ Solenoid-2 : ...  │ │
 └────────────────────────────────────────────────────────────────────────────────┘
```

| Part | Widget | Configured by |
|---|---|---|
| Table pages (Page spin box / Page menu) | `TableWidget` (`SHOW_COLUMN_BUTTONS=NO`: no LLRF buttons) | `Database/TableDataBase.ini`, `Do Channel Settings.csv` |
| Meter panels (2 × 4) | `MeterPanel` → `MeterWindow` = `SelectionBar` (A / R, double-line) + `MeterGauge` (dial, or linear/log for vacuum) | `Ai Channel Settings.csv`, `METER_PANEL_<p>_WINDOW_<w>` |
| Sliders tab (2 × 3) | `AnalogControlPanel` | `Ao Channel Settings.csv`, `ACWINDOW_<n>_DEFAULT` |
| LTS tab | `LtsEditor` (setpoint + readback per cell, write on Enter) | `LTS_ROW_*` in Settings.ini |
| Vacuum Graph tab | `VacuumGraph` (time of day vs pressure, log; readings; CSV logging) | `Database/VacuumSettings.ini` |

Table colours: names dark green (`NAME_COLUMN_COLOR`), AO columns dark red
(`AO_COLUMN_COLOR`), AI blue (`FONT_COLOR`), DI red when 1 / grey when 0, DO
buttons with LED and the PV's state text (`ZNAM`/`ONAM`), rows honeydew /
oldlace.

## Menus

* **File**: Save screenshot (Ctrl+P, to `SCREEN_SHOT_FILE_PATH`), Exit (Ctrl+Q, asks first; `CONFIRM_EXIT=NO` to skip).
* **Setting**: Reset meters to defaults; show the configuration folder.
* **Help**: Manual (`HELP_FILE`, opened with `HELP_FILE_READER`), keys.
* **About**: About LEHIPA (`ABOUT_LEHIPA`), Contributors (`ABOUT_CONTRIBUTORS`), About Qt.
* **Page**: previous / next (Ctrl+PgUp / Ctrl+PgDown) and one entry per table page.
* **User**: **Control mode** / **Monitor mode**. Monitor mode is read only: every
  write in the application is refused (`ParasPVManager::setWritesEnabled(false)`),
  the Sliders and LTS tabs are disabled, the title says "Monitor Mode".
* **Option**: show/hide meter panels and sliders, **Fit to screen**, full screen (F11).

### Screen size

The console is laid out for 1920×1080 and adapts to the screen it opens on:

* the table and the two meter panels share the width through a splitter; the
  meter panels get 240 px on a full-HD screen and are scaled down on smaller
  ones (at least 150 px), the table takes the rest;
* the Sliders/LTS tabs get their designed height where it fits and at most
  ~40 % of the screen height; the table and meters take the rest;
* the meters, sliders and LTS grid scroll instead of pushing the window past
  the screen edge, so nothing is cut off on a laptop screen;
* drag the splitter handles to taste: the positions are remembered per screen
  size, and Option ▸ Fit to screen goes back to the automatic layout.

Several consoles can run at once; each takes the lowest free instance number
(lock files `lehipa-console-<n>.lock` in the temp folder), shown in the title.
The operator's meter choices are remembered per user (`~/.config/LEHIPA/LEHIPA_GUI.conf`);
Setting ▸ Reset meters goes back to Settings.ini.

## Configuration (`config/`)

`Settings.ini` keeps the QE keys; new ones are marked `(new)` in the file.
The PV names follow the site files in LINAC_RFCONTROL (`SIM1:`, `LTS:`, `ECR:`,
`ECR_MAGNETRON:`, `VACUUM:`). Rows and PVs that were not in those files
(LEBTSolTemp, FC Gains/FC-1..3, W Flow, RFL Temp, Pulse Mod, the PS status DIs,
the LTS `_SET` setpoints) use **assumed names: replace them with the real
ones** in `Database/TableDataBase.ini` and `Settings.ini`.

## Build and run

```
# Not built by paras-apps.pro at present: LEHIPA uses TableWidget::pageCount()
# and pageChanged(), which ParasQt/Linac does not have. Once they are added,
# add LEHIPA to APPS in paras-apps.pro, then:
mkdir -p build && cd build && qmake ../paras-apps.pro && make -j"$(nproc)"
../bin/LEHIPA ../Apps/LEHIPA/config             # control mode
../bin/LEHIPA ../Apps/LEHIPA/config --monitor   # read only
```

## Try it without hardware

`sims/` (paras-apps) generates soft records for every PV in the configuration
(104 records), with the values and state texts of the console screenshot:
setpoints with readbacks that follow them, PS ON / On / zero / one / OUT /
LTS On / HV Off / Local states, LTS times, wandering vacuum gauges.

```
cd sims && make                  # lehipa_sim.db from Apps/LEHIPA/config, and simioc
cd iocBoot/ioclehipa && ../../bin/LINUX/simioc st.cmd
```

Checked on the PARAS 4.7 IOC: all 104 records load; `SIM1:Sol1_Current` 67 A
(display limits 0..200), `SIM1:BO0B` PS ON, `LTS:LTS_On_Off_RB` LTS On,
`PMOD:Local_Remote` Local, a write to `LTS:Rep_Rate_Time_SET` shows on
`LTS:Rep_Rate_Time`, the vacuum PVs change every second.

## Verification status

The new sources (meters, vacuum graph, LTS editor, window, main) pass a syntax
check against stub Qt headers. They have not been compiled with real Qt or run
here. Please send any build errors.
