# TIFRLinac — LINAC Master Control Station on ParasQt

A ParasQt rebuild of the Java "LINAC MASTER CONTROL STATION" screen. It uses the
PARAS client (PVA and CA through `ParasPVManager`). There is no QEFramework and
no JCA.

## Screen layout (top to bottom)

| Area | What it is |
|---|---|
| Toolbar | Open / copy PV list / reload · **LIN1**, **LIN2** (page select) · **LoopOff**, **LoopOn**, **FBMAX**, **FBMIN** (commands) · **McsConfig** (shows the loaded configuration) |
| Resonator bar | Yellow buttons, one per resonator (`SB`, `M1R1` … `M7R4`). The selected one drives the slider panels and the pulse tuner. |
| Main table | Row 0 is the red **M R** cell followed by the teal cavity buttons of the current page. The rows below it hold the per-cavity PVs. |
| Slider panels | Pink `LPHS` panels: a slider with a "<->" fine-step button (left click = −step, right click = +step, hold to repeat). |
| Tabs | **PlsTunerPanel** (M*R* OnTime / OffTime, "<->" applies) · **FCBPMSelect** (placeholder) |

### How the DI and DO rows are arranged (as on the Java screen)

The digital **inputs** are not a separate panel. **LOCK** and **CARD** sit in the
same block as the analog readbacks (AMPER, PHAER, FDAMP, FPWR, RPWR, AMFOD,
AMFOT, AMFTS), directly under them:

* they share the white name cell and the blue text cell;
* each cell shows the PV's enum string (for example `LOCKED` / `UNLOCKED`);
* they are read-only, with an alarm colour as the background.

The digital **outputs** come after that block. **PHFB, AMFB, AMPLR, LOOP, LOOP**
have a **grey** name cell, and each cell is a radio button labelled with the
current state (`OFF`, `ON`, `CW` …). A click toggles the output (writes
1 − current). It only writes once the PV is connected and its value is known.
The second LOOP row is the loop mode (`LOOPMODE`, labelled "LOOP").

Which rows are inputs and which are outputs is set by `[rows] values=` and
`[rows] outputs=` in the INI file. To move a DI or DO, edit those lists. The code
does not need to change.

## Configuration (`tifrlinac.ini`)

```
[general]    title, pvPrefix, pvPattern={res}:LLRF:{row}
[resonators] names=SB,M1R1,...
[pages]      names=LIN1,LIN2 ; LIN1=SB,PHS,***,***,M1R1,...  (*** = empty column)
[rows]       values=AMPER,...,LOCK,CARD   outputs=PHFB,AMFB,AMPLR,LOOP,LOOPMODE
[rowLabels]  LOOPMODE=LOOP
[rowPVs]     ROW=pattern   (override the PV name of one row)
[sliders]    count, columns ; [slider1] name, set, readback, step, autoScale, min, max
[commands]   names=LoopOff,... ; [command_LoopOff] pv, value, confirm
[pulse]      onTime, offTime, defaultOn, defaultOff, labels
```

* A pattern containing `://` is used exactly as written. Any other pattern gets
  `pvPrefix` added in front of it.
* A command with `pv` set writes `value` to that PV on every resonator of the
  current page, after a confirmation dialog that lists the PVs.

**Assumptions (please check against the real IOC):**

* The PV names follow the LLRF convention `CAV:LLRF:FIELD`.
* FBMAX and FBMIN have no PV yet, so they are disabled.
* Sliders 2–4 have no PVs.
* FCBPMSelect and the two empty pulse panes are not configured.

## PARAS icon

The PARAS logo (`docs/images/paras-logo.png`) is compiled into the
binary through `tifrlinac.qrc`, so nothing has to be shipped next to it:

* the window, taskbar and Alt-Tab icon use `IMAGES/paras-icon-{16..256}.png`: the logo on a
  navy rounded tile with a gold edge, colours boosted. Sizes up to 48 px show only the "P"
  mark (thickened) because the ARAS lettering cannot be read that small;
* the right end of the toolbar shows the tile icon and the name PARAS;
* the logo appears in Help ▸ About.

`make install` also installs `tifrlinac.desktop` and the icons into the
hicolor theme, so the app shows up with the PARAS icon in the desktop menu:

```
cd build && qmake PREFIX=$HOME/.local ../paras-apps.pro && make && make install
```

## Build and run

```bash
mkdir -p build && cd build                       # in the paras-apps package
qmake ../paras-apps.pro && make -j"$(nproc)"      # PARAS: configure/RELEASE.pri
../bin/TIFRLinac --config ../Apps/TIFRLinac/tifrlinac.ini
```

Without `--config`, the app looks for `tifrlinac.ini` in the current directory,
then beside the executable. The app links the PARAS client library from `$PARAS/lib/LINUX`.

## Try it without hardware

`sims/` (paras-apps) generates soft records for every PV in the INI file
(570 records with the default INI):

* ai/bi readbacks;
* bo outputs;
* LPHS: an ao setpoint, plus an ai readback that follows it through `CP`;
* pulse ao records.

```
cd sims && make                  # tifrlinac_sim.db from Apps/TIFRLinac/tifrlinac.ini, and simioc
cd iocBoot/ioctifrlinac && ../../bin/LINUX/simioc st.cmd
```

This was checked on the PARAS 4.7 IOC:

* `pvget` reads AMPER, LOCK (`UNLOCKED`) and LOOPMODE (`CW`);
* `pvput LPHS_SET 42.5` makes `LPHS` read back 42.5;
* `caput LOOP 1` reads back `ON`;
* PULSE_OFF reads 2000.

## Verification status

The sources pass a syntax check against stub Qt headers. They have **not** been
compiled with real Qt 5.15, and the GUI has not been run here. Please report any
build errors and they will be fixed.
