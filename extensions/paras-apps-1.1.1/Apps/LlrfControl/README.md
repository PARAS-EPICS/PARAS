<p align="center"><img src="../../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# LlrfControl

LLRF control for the four RF stations (**RFQ, SB, DTL1&2 tank, DTL3&4
tank**) in one window, laid out like RFControl. It uses the records of the
LLRF board IOC (`llrf_lehipa_pv.db`, `llrf_lehipa_float.db`) under their own
names: `$(P)$(R)<name>`, for example `2:BUNCHER:SP_AMP`.

- **Table:** the CSS LLRF panel's fields, one column per station. Setpoints
  write `X` and show the board's readback `X_RBV`. Buttons work the same way
  (`RF_ON` written, `RF_ON_RBV` shown). There are lock, loop and fault lamps,
  and menus for the mbbo records (cavity mode, SRAM clock, trigger type,
  record length, low-speed DACs).
- **Configure menu > Acquisition channels:** the six SRAM channel selections
  `SRAM_1`…`SRAM_6` (the six unlabelled boxes of the CSS panel). Each one
  sets what its channel acquires: ADC data, the TEST1234 pattern, the SRAM
  ADDR ramp (sawtooth), CORDIC outputs, FP1/RP1 amplitude and phase, and so
  on. It's a table like the main one, one column per station. More
  windows can be added in `[configure]`.
- **Graphs** for the selected station: **Forward power, Reflected power,
  Pickup**, from the SRAM channels `SRAM_3_WAV`, `SRAM_5_WAV` and
  `SRAM_1_WAV`. Above each graph is that channel's `SRAM_n` menu, which sets
  what the channel records (FP1 AMP, RP1 AMP, CORDIC PICKUP AMP). The graphs
  also have a peak readout, a cursor readout and a **Hold** box.
- **Sliders: the same as RFControl's.** These are `AnalogControlWindow`s from
  the Linac library. Each has Assign/Release, the slider, the S/M/F rate
  selector, precise ⇔ steps and continuous `<< || >>`; the bar shows
  "name : readback". Any rotator of any station can be assigned to any
  window, and selecting a station puts its pickup, forward and reflected
  rotators in windows 1–3.

- **Tooltips** give each record's description (its DESC, which pvAccess
  carries as `display.description`), never PV names. A record without DESC
  shows its row label ("SB Setpoint: Amplitude"). The status bar also names
  rows, not PVs.
- **Configuration for operators** is one binary file, `llrfcontrol.bin`, that
  can't be read as text and is refused if edited (see below).

![LlrfControl, operator build reading llrfcontrol.bin, on the soft IOC](images/llrfcontrol.png)

SB's pickup rotator moved to 100° with the slider: the loop rings and
saturates, and the lock lamps go red.

![SB with the pickup rotator 100 degrees off](images/llrfcontrol_unlocked.png)

Configure > Acquisition channels: SB's SRAM 2 is set to the SRAM ADDR ramp.

![The Acquisition channels window](images/llrfcontrol_configure.png)

## Build and run

```bash
mkdir -p build && cd build                       # in the paras-apps package
qmake ../paras-apps.pro && make -j"$(nproc)"      # PARAS: configure/RELEASE.pri
                                                  # builds lib/ (Core, Linac), then bin/LlrfControl
../bin/LlrfControl                                # config: Apps/LlrfControl/config
../bin/LlrfControl --cavity SB                    # start on SB
../bin/LlrfControl --list-pvs                     # every PV it uses (512) and exit
../bin/LlrfControl --show-pv-names                # engineers: tooltips also give PV names
```

The app finds the IOCs through the usual `EPICS_PVA_*` environment; set
`protocol = ca` in `[window]` to use Channel Access instead. To test without
hardware, use the soft IOC in [`sims/`](../../sims/README.md) (`iocBoot/iocllrfsim`): it runs your two db
files on four simulated boards.

## Binary configuration for operators

Engineers keep and edit the text files in `config/`. For the control room,
pack them into one file and give operators a build that reads only that file.

```bash
# 1. engineer: test with the text config, then pack it (validates it first)
bin/LlrfControl --pack Apps/LlrfControl/config      # writes Apps/LlrfControl/config/llrfcontrol.bin

# 2. the operators' build (its own build folder; it replaces bin/LlrfControl)
mkdir -p build-operator && cd build-operator
qmake CONFIG+=llrf_binary_only ../paras-apps.pro && make -j"$(nproc)" && cd ..

# 3. deploy for operators: program, Qt and llrfcontrol.bin, no text config
tools/deploy.sh --operator -o /opt/llrf LlrfControl
```

**What the file is:** `llrfcontrol.ini` and every file it names, compressed
and XOR-scrambled with a key built into the program, plus a SHA-256
checksum. A text editor or `strings` shows nothing readable. If even one
byte is changed, the program refuses to start: "the configuration is
damaged, was edited, or was packed with another key".

**The operators' build** (`CONFIG+=llrf_binary_only`):
- reads only `llrfcontrol.bin`, from the current folder, the program's
  folder or `config/` next to it, and refuses a `.ini`;
- has no `--pack`, `--list-pvs` or `--show-pv-names`, and no built-in
  config folder;
- shows no PV names anywhere.

**Site key:** build with `qmake LLRF_CONFIG_KEY=<your key>` to use your own
key. The build that packs and the build that reads must use the same key;
a file packed with another key is refused.

**Limits, to be clear:** this keeps the configuration from being read or
changed casually. It is not encryption against someone who has the program
and takes it apart, since the key is inside it. For that, rely on file
ownership and permissions: the files owned by an engineering account,
operators without write access, and the text `config/` folder not on
operator machines.

## Safety

- **RF and RF output** ask "Switch … ON?" before writing. OFF is never asked.
- **Nothing is written before its value has arrived:** setpoints, buttons and
  menus stay disabled until then.
- **Setpoint cells** write only on Enter; Esc, or leaving the cell, puts the
  readback back.
- **A write the board refuses:** the setpoint record keeps the value but goes
  into WRITE alarm, as in EPICS. The cell gets a red border with the reason
  in its tooltip, and the status bar shows `ALARM <pv>: <reason>`. The cell
  keeps showing the readback, which is what the board really has. Any MAJOR
  or INVALID alarm with a message also goes to the status bar.

## Configuration (`config/`)

`llrfcontrol.ini`:

| Section | What |
|---|---|
| `[cavities]` | `KEY = column title \| $(P)$(R)` prefix |
| `[table]` | the rows file (`llrf_table.csv`) |
| `[configure]` | `menu item = rows file`: an item of the Configure menu opening that table (`Acquisition channels = llrf_acquisition.csv`) |
| `[sliders]` | `windows`, `follow_selection`, `range` (when the PV has no DRVL/DRVH), then one line per rotator in the fields of RFControl's `Ao Channel Settings.csv`: `signal = name \| process PV (shown in the bar) \| step \| major \| minor` |
| `[plots]` | `signal = title` per graph; `source.<graph> = <mbbo>` for the menu above it; `time_step` = PV with µs per sample (empty: samples) |
| `[pvmap]` | `<KEY>.<signal> = PV` for any name that does not follow the prefix |
| `[window]` | `title`, `protocol` |

All of `config/` goes into `llrfcontrol.bin` with `--pack`.

`llrf_table.csv` holds one line per row: `section, label, signal, kind,
units, options`.
- Kinds: `value`, `set`, `toggle`, `led`, `menu`, `button`.
- Options:
  - `rbv`: show `<signal>_RBV`; `rbv=NAME` shows another PV.
  - `labels=OFF|ON`: the texts for 0/1. Your bo records all say Stop/Run;
    the bi readbacks say Done/Running.
  - `confirm`: ask before ON.
  - `nolamp`: no lamp.
  - `text=Load`: the button text.

Rows can be reordered, removed or added without rebuilding.

## What the table shows

Main table (81 rows):

| Table row | Record written / read | Shown from | Cell |
|---|---|---|---|
| Status: RF | `RF_ON` | `RF_ON_RBV` | button (shows OFF / ON, asks before ON) |
| Status: RF output | `RF_ON_OP` | `RF_ON_OP_RBV` | button (shows OFF / ON, asks before ON) |
| Status: Feedback | `FB` | `FB_RBV` | button (shows OFF / ON) |
| Status: Loop | `LOOP_RBV` |  | lamp |
| Status: Amplitude lock | `AMP_LOCK` |  | lamp |
| Status: Phase lock | `PHASE_LOCK` |  | lamp |
| Status: External fault | `FAULT_STATUS` |  | lamp |
| Status: Lock threshold | `LCK_THR` | `LCK_THR_RBV` | setpoint |
| Status: Mode | `PL_CW` | `PL_CW_RBV` | button (shows PULSE / CW) |
| Status: Mode (board) | `PL_MODE_RBV` |  | readback |
| Status: Pulse source | `PL_SRC` | `PL_SRC_RBV` | button (shows INT / EXT) |
| Status: On time | `PL_ON` | `PL_ON_RBV` | setpoint |
| Status: Off time | `PL_OFF` | `PL_OFF_RBV` | setpoint |
| Status: Cavity mode | `CVTY_MODE` |  | menu |
| Readbacks: Pickup power | `PKP_DBM` |  | readback |
| Readbacks: Forward power | `FP_DBM` |  | readback |
| Readbacks: Reflected power | `RP_DBM` |  | readback |
| Readbacks: Pickup amplitude | `PKP_AMP` |  | readback |
| Readbacks: Pickup amplitude error | `PKP_AMP_ERR` |  | readback |
| Readbacks: Pickup phase | `PKUP_PHA` |  | readback |
| Readbacks: Pickup phase error | `PKUP_PHA_ERR` |  | readback |
| Readbacks: Forward phase | `FP_PHA` |  | readback |
| Readbacks: Phase difference | `PHA_DIFF` |  | readback |
| Readbacks: Detuning | `DETUNE` |  | readback |
| Readbacks: Frequency tracking | `FREQ_REG_TRACK` |  | readback |
| Setpoint: Amplitude | `SP_AMP` | `SP_AMP_RBV` | setpoint |
| Setpoint: Phase | `SP_PH` | `SP_PH_RBV` | setpoint |
| Setpoint: Setpoint I | `SP_I_RBV` |  | readback |
| Setpoint: Setpoint Q | `SP_Q_RBV` |  | readback |
| Setpoint: Setpoint table length | `SP_TB_LEN` | `SP_TB_LEN_RBV` | setpoint |
| Setpoint: Load setpoint table | `LD_SP` |  | command |
| Error: Error I | `ERR_I_RBV` |  | readback |
| Error: Error Q | `ERR_Q_RBV` |  | readback |
| Controller: P gain | `P_GAIN` | `P_GAIN_RBV` | setpoint |
| Controller: I gain | `I_GAIN` | `I_GAIN_RBV` | setpoint |
| Controller: Assisted feedback | `ASDT_FB` | `ASDT_FB_RBV` | button (shows OFF / ON) |
| Controller: Assisted P gain | `ASDT_P_GAIN` | `ASDT_P_GAIN_RBV` | setpoint |
| Controller: Assisted I gain | `ASDT_I_GAIN` | `ASDT_I_GAIN_RBV` | setpoint |
| Controller: Conditioning gain low | `CM_G_L` | `CM_G_L_RBV` | setpoint |
| Controller: Conditioning gain high | `CM_G_H` | `CM_G_H_RBV` | setpoint |
| Feedforward: Amplitude | `FF_AMP` | `FF_AMP_RBV` | setpoint |
| Feedforward: Phase | `FF_PH` | `FF_PH_RBV` | setpoint |
| Feedforward: FF I | `FF_I_RBV` |  | readback |
| Feedforward: FF Q | `FF_Q_RBV` |  | readback |
| Phase rotator (pickup): Rotator phase | `PH_ROT_IP` | `PH_ROT_IP_RBV` | setpoint |
| Phase rotator (pickup): Pickup I | `PH_ROT_IP_I_RBV` |  | readback |
| Phase rotator (pickup): Pickup Q | `PH_ROT_IP_Q_RBV` |  | readback |
| Phase rotator (pickup): Pickup phase | `PH_ROT_IP_PH_RBV` |  | readback |
| Forward power: Rotator phase | `FP_PH_ROT` | `FP_PH_ROT_RBV` | setpoint |
| Forward power: Forward phase (rotated) | `PH_ROT_FP_PH_RBV` |  | readback |
| Forward power: LP filter | `FP_LP_FL` | `FP_LP_FL_RBV` | setpoint |
| Forward power: LP2 I out | `FP_LP_FL_I_RBV` |  | readback |
| Forward power: LP2 Q out | `FP_LP_FL_Q_RBV` |  | readback |
| Reflected power: Rotator phase | `RP_PH_ROT` | `RP_PH_ROT_RBV` | setpoint |
| Reflected power: LP filter | `RP_LP_FL` | `RP_LP_FL_RBV` | setpoint |
| Reflected power: LP3 I out | `RP_LP_FL_I_RBV` |  | readback |
| Reflected power: LP3 Q out | `RP_LP_FL_Q_RBV` |  | readback |
| Filters: LPF reference pole | `REF_LP_FL` | `REF_LP_FL_RBV` | setpoint |
| Filters: Reference phase | `REF_PHA` | `REF_PHA_RBV` | setpoint |
| Filters: Pickup power pole | `PK_LP_FL` | `PK_LP_FL_RBV` | setpoint |
| Filters: Phase detector LPF | `PHD_LP_FL` | `PHD_LP_FL_RBV` | setpoint |
| Channels: CH5 | `CH5_DBM` |  | readback |
| Channels: CH6 | `CH6_DBM` |  | readback |
| Channels: CH7 | `CH7_DBM` |  | readback |
| Channels: CH8 | `CH8_DBM` |  | readback |
| Leakage: Leakage amplitude | `LEAKAGE_AMP` | `LEAKAGE_AMP_RBV` | setpoint |
| Leakage: Leakage phase | `LEAKAGE_PH` | `LEAKAGE_PH_RBV` | setpoint |
| Leakage: Leakage I | `LEAKAGE_I_RBV` |  | readback |
| Leakage: Leakage Q | `LEAKAGE_Q_RBV` |  | readback |
| DDS: PI DDS | `PI_DDS` | `PI_DDS_RBV` | button (shows OFF / ON) |
| DDS: DDS tracking | `DDS_TRACKING` | `DDS_TRACKING_RBV` | button (shows OFF / ON) |
| Acquisition: Acquisition | `ACQ_ON` | `ACQ_ON_RBV` | button (shows OFF / ON) |
| Acquisition: Manual acquisition | `MAN_ACQ_ON` | `MAN_ACQ_ON_RBV` | button (shows OFF / ON) |
| Acquisition: Acquire all memory | `ACQ_ALL_MEM` | `ACQ_ALL_MEM_RBV` | button (shows OFF / ON) |
| Acquisition: Read all SRAM | `READ_ALL_SRAM` | `READ_ALL_SRAM_RBV` | button (shows OFF / ON) |
| Acquisition: SRAM clock | `SRAM_CLK` |  | menu |
| Acquisition: Trigger type | `TRIG_TYPE` |  | menu |
| Acquisition: Record length | `REC_LENGTH` |  | menu |
| Acquisition: Low-speed DAC 1 | `LSDAC_1` |  | menu |
| Acquisition: Low-speed DAC 2 | `LSDAC_2` |  | menu |
| Cavity: Resonance frequency | `CVTY_FREQ` | `CVTY_FREQ_RBV` | setpoint |

Configure > Acquisition channels (6 rows):

| Table row | Record written / read | Shown from | Cell |
|---|---|---|---|
| SRAM channels: SRAM 1 | `SRAM_1` |  | menu |
| SRAM channels: SRAM 2 | `SRAM_2` |  | menu |
| SRAM channels: SRAM 3 | `SRAM_3` |  | menu |
| SRAM channels: SRAM 4 | `SRAM_4` |  | menu |
| SRAM channels: SRAM 5 | `SRAM_5` |  | menu |
| SRAM channels: SRAM 6 | `SRAM_6` |  | menu |

Prefixes: `2:BUNCHER:` (SB) is taken from the CSS screen (`2:BUNCHER:SRAM_1_WAV`).
**`1:RFQ:`, `3:DTL12:` and `4:DTL34:` are placeholders:** put the real
`$(P)$(R)` in `[cavities]`. Then check every PV, with its type, against the
real IOCs:

```bash
python3 Tests/check_llrfcontrol_pvs.py      # from the package; PARAS client tools on PATH, or --bin DIR
```

## Things in the db files to know

These came up while connecting the app to `llrf_lehipa_float.db` /
`llrf_lehipa_pv.db`. The first four are fixed in `llrf_lehipa-db.patch`
(delivered with this release; it covers both files and replaces the earlier
`llrf_lehipa_float-limits.patch`). Apply it with `patch -p1` in the IOC's
top folder, or use the two corrected files delivered with it.

0. **No DESC on any record.** The patch adds one to every live record (153),
   written from the record names and the CSS labels, all within 40
   characters: for example `SP_AMP` "Setpoint amplitude", `SP_AMP_RBV`
   "Setpoint amplitude readback", `PH_ROT_IP` "Pickup phase rotator (deg)".
   **Please check them**, especially the names whose meaning I inferred:
   `ASDT_*` ("ASDT feedback", "ASDT P gain"), `CM_G_*` ("CM gain"),
   `PHASE_DIFF_U`, `FREQ_REG_TRACK`, `DECM_*` ("decimated").

1. **Rotator limits:** `PH_ROT_IP`, `FP_PH_ROT` and `RP_PH_ROT` have no
   DRVL/DRVH/LOPR/HOPR/EGU. RFControl's slider takes its range from them,
   and its continuous movement stops at the display limits. The patch adds
   -180..180 deg (also LOPR/HOPR/EGU on the `_RBV`s). Without it the app
   uses `range` from the ini.
2. **`CM_G_H_RBV` reads the asyn parameter `CM_G_L`,** so the high
   conditioning gain shows the low gain's value. The patch makes it read
   `CM_G_H`.
3. **`SP_Q` and `SP_Q_RBV` both define field `sp_q`** of the PVA group
   `$(ADDR):llrfBoard`, so the group is rejected. PARAS stops at iocInit;
   EPICS QSRV complains too. The patch names the readback's field
   `sp_q_rbv`, like the other readbacks.
4. **The output phase rotator** (CSS "PH ROTATOR O/P": `PH_ROT_OP`,
   `_WRITE`, `_SYNC`, `_RBV`) is commented out in the db, so it has no
   slider. Uncomment the `PH_ROT_OP` line in `[sliders]` when the records
   are back.
5. **The SRAM waveforms** (`SRAM_1_WAV`…`SRAM_6_WAV`, `DETUNE_WAV` on the
   CSS graphs) are not in these two files; they come from another db. The
   graphs use those names.
6. **Not in the db at all, so not shown:** the CSS panel's Quality factor
   and Detune calibration fields. `QUIT` and the `llrf_lehipa:version`
   string are left out on purpose. (The six unlabelled boxes are the SRAM
   channel selections, now in Configure > Acquisition channels.)

## Files

| File | What |
|---|---|
| `main.cpp` | arguments (`--cavity`, `--list-pvs`, config path) |
| `llrfconfig.*` | reads `llrfcontrol.ini` and the table file; PV names |
| `llrfwindow.*` | the window: table, graphs, RFControl slider windows, station selection |
| `pvcells.*` | table cells; `PvHub` delivers each PV's updates to its cells |
| `waveformplot.*` | the graph |
| `llrfcontrol.qrc` | RFControl's images (`../RFControl/IMAGES`), which the slider windows use |
| `../../sims/` | soft IOC running the site db files on four simulated boards (`llrfsimApp`, `iocBoot/iocllrfsim`); the PV check is `Tests/check_llrfcontrol_pvs.py` |

## Checked

- **Real Qt build:** built against Qt 5.15.13 (with the Linac slider code)
  and run headless against the soft IOC. A test drove the window itself,
  40 checks, passing on every fresh run:
  - all 503 PVs connect;
  - RF ON answered No stays off, Yes switches on, and the button follows
    `RF_ON_RBV`; the loop and lock lamps follow;
  - a setpoint written to `SP_AMP` shows `SP_AMP_RBV`, and the pickup
    follows it;
  - the board refusing `PL_ON = 0` shows as a red border, a tooltip and an
    ALARM line in the status bar, and the readback stays 300; Esc writes
    nothing, and a good write clears the alarm;
  - Mode PULSE/CW gives PULSED/CONTINOUS;
  - the SRAM channel menus write;
  - RFControl's slider windows: 4 windows; window 1 follows SB; range
    -180..180; a precise step writes +0.1°; the slider at 100° unlocks the
    loop, the bar shows 100 deg, and back at 0 it relocks; the windows
    follow DTL1&2; a window assigned by hand to "RFQ FWD ROT" drives
    `1:RFQ:FP_PH_ROT`;
  - Configure > Acquisition channels opens, its SRAM 2 menu shows the IOC's
    choice, and selecting SRAM ADDR makes `SRAM_2_WAV` the ramp;
  - Feedback OFF/ON gives LOOP OPEN/CLOSED; Load; Hold;
  - tooltips: the setpoint shows its DESC "Setpoint amplitude", the lock lamp
    "Amplitude lock status"; none of the 731 tooltips contains a PV name; the
    status bar says "wrote SB Setpoint: Amplitude".
- **Binary configuration:**
  - `--pack` writes a 3 KB file with no readable text;
  - it gives the same 512 PVs as the text config;
  - one byte changed: refused;
  - a build with another key: refused;
  - the operators' build refuses the `.ini` and `--list-pvs`, and runs from
    a folder holding only the program and `llrfcontrol.bin` (the
    screenshot).
- **`Tests/check_llrfcontrol_pvs.py --sim`:** 512/512 PVs with the right
  types, the same list as `--list-pvs`. On every station, RF on locks,
  pickup rotator +100° unlocks, and back locks.
- **`Tests/check_llrfcontrol.sh`:** compiles against the Qt stand-in.
