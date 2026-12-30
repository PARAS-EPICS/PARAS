<p align="center"><img src="../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# sims — simulators for the paras-apps GUIs (Linux)

One PARAS TOP with every simulator of the package, so each GUI can be tried
and tested without hardware. It is released with the GUIs (paras-apps
1.1.0), so the simulated PVs always match their configuration. It reads PARAS
from the package's `configure/RELEASE.pri` (and `RELEASE.local.pri`), the
file the Qt build uses; a `configure/RELEASE.local` here overrides it.

```bash
cd $APPS/sims && make            # APPS: the paras-apps package -> bin/LINUX/llrfsim, simioc
cd iocBoot/<ioc> && ../../bin/LINUX/<program> st.cmd
```

| IOC (`iocBoot/`) | Program | For | PVs |
|---|---|---|---|
| `iocllrfsim` | `llrfsim` | LlrfControl | the site LLRF records on four simulated boards (`1:RFQ:`, `2:BUNCHER:`, `3:DTL12:`, `4:DTL34:`) |
| `ioctifrlinac` | `simioc` | TIFRLinac | every PV of `Apps/TIFRLinac/tifrlinac.ini` (generated) |
| `ioclehipa` | `simioc` | LEHIPA | every PV of `Apps/LEHIPA/config` (generated) |
| `iocrfcontrol` | `simioc` | RFControlOperator | one LLRF controller, `LLRF:CAV01:` |
| `iocsteerer` | `simioc` | SteererPanel (`steerer-soft.ini`) | two Delta PSC232 supplies, `STEERX`, `STEERY` |
| `iocsys9100` | `simioc` | MultiKeyDemo | two SYS-9100 supplies, `STEERX`, `STEERY` |
| `iocrunmanager` | `simioc` + paras-sequencer's `seqApp` | RunManager | three cavities (SB, M1R1, M1R2) and the machine; ports in its `st.cmd` |

Run one at a time on a machine (they share the default PVA port), except
`iocrunmanager`'s pair, which its `st.cmd` puts on separate ports. Then start
the GUI from `$APPS/bin` with `EPICS_PVA_ADDR_LIST=127.0.0.1 EPICS_PVA_AUTO_ADDR_LIST=NO`.

| Folder | What |
|---|---|
| `llrfsimApp/` | `llrfsim`: the LLRF board simulator (driver) and the site LLRF db files |
| `softApp/` | `simioc`: records only. `tifrlinac_sim.db` and `lehipa_sim.db` are generated at build time from the GUIs' configuration (`tifrlinac_sim_db.py`, `lehipa_sim_db.py`); the others are in `softApp/Db` (`README.soft-db.md` for the supply databases) |
| `tools/asyn2paras.py` | converts an EPICS asyn db to PARAS DTYP "Driver" (used for the LLRF files) |

The PV checks are in `../Tests`: `check_llrfcontrol_pvs.py --sim` (with
`iocllrfsim`) and `check_runmanager_pvs.py` (starts its own IOCs).

## LLRF simulator (`iocllrfsim`)

`llrfsim` runs **the site's own LLRF board records** (with the DESC fields of
`llrf_lehipa-db.patch`, which the GUI's tooltips show) (`llrf_lehipa_pv.db`,
`llrf_lehipa_float.db`) for four stations, each on a simulated board. The PVs
therefore have the real names (`2:BUNCHER:SP_AMP`, `2:BUNCHER:RF_ON_RBV`, …),
and the GUI is tested exactly as it will run against the real IOCs.

```bash
cd $APPS/sims/iocBoot/iocllrfsim && ../../bin/LINUX/llrfsim st.cmd
$APPS/bin/LlrfControl                 # another terminal
```

All stations start with RF OFF, and every SRAM channel starts on ADC data:
the menus have PINI, as on the real IOC. Switch RF on in the table (it asks
first), and choose FP1 AMP / RP1 AMP / CORDIC PICKUP AMP in the menus above
the graphs.

### Where the records come from

| File in `llrfsimApp/Db` | What |
|---|---|
| `llrf_lehipa_pv.db`, `llrf_lehipa_float.db` | the site files, converted from asyn to DTYP "Driver" by `asyn2paras.py` (only DTYP and the `@asyn(...)` links change), after `llrf_lehipa-db.patch` (DESC on every record, rotator limits, CM_G_H_RBV, the SP_Q_RBV group field) |
| `llrfSimExtras.db` | what the site files don't have: `SRAM_1_WAV`…`SRAM_6_WAV`; `PH_ROT_OP` (+`_RBV`), the output rotator, which is commented out in the site file; `CVTY_QL`, `SIM_DETUNE` (test knobs) |

The `info(Q:group)` tags are kept, so the IOC also serves the PVA group
`<ADDR>:llrfBoard` of each station.

To regenerate the two files after a change to the site db:

```bash
python3 tools/asyn2paras.py /path/to/db/llrf_lehipa_float.db > llrfsimApp/Db/llrf_lehipa_float.db
```

Prefixes are set in `st.cmd`: `P=2:,R=BUNCHER:` for SB, and placeholders
`1:RFQ:`, `3:DTL12:`, `4:DTL34:` for the others. Keep them the same as
`[cavities]` in the app's `llrfcontrol.ini`.

### The simulated board

`llrfSimConfigure(port, fullScaleKW, outputCalDeg, loadedQ)` creates one
board (`llrfsimApp/src/llrfSimDriver.cpp`). Its parameters are the asyn
parameter names of the site records, and its defaults are the CSS panel's
values (SP 0.18 at 90°, FF 0.313, P 3.75, I 0.04, on time 300 µs, …). On
each pulse it computes 8192 samples:

- **Filling:** a critically coupled cavity with τ = 2Q<sub>L</sub>/ω₀
  (`CVTY_QL`, `CVTY_FREQ`) and a slow ±800 Hz detuning drift (plus
  `SIM_DETUNE`).
- **Feedback:** PI feedback (`P_GAIN`, `I_GAIN`, on when `FB` = Run) on the
  pickup seen through `PH_ROT_IP`, plus feedforward (`FF_AMP`, `FF_PH`).
  The drive is rotated by `PH_ROT_OP` and limited to amplitude 1.0.
  `SP_TB_LEN` ramps the setpoint.
- **Loop phase:** `PH_ROT_IP + PH_ROT_OP − outputCal`. Near 0 the loop
  locks; beyond about ±70° it rings and the lock lamps go red, so the
  sliders really matter.
- **Readbacks:**
  - I/Q in counts (8192 = 1.0, so SP 0.18 at 90° gives `SP_Q_RBV` 1474);
  - `PKP_DBM`, `FP_DBM`, `RP_DBM` in dBm;
  - phases: `PKUP_PHA`, `FP_PHA`, `PHA_DIFF`;
  - `DETUNE` in Hz;
  - `AMP_LOCK` / `PHASE_LOCK` (judged over the whole flat top, against
    `LCK_THR` %), `LOOP_RBV`, `PL_MODE_RBV`; `FAULT_STATUS` stays
    NO EXTERNAL FAULT.
- **SRAM channels:** each holds what its `SRAM_n` selection says, as 16-bit
  samples:
  - ADCn DATA (raw IF);
  - CORDIC PICKUP AMP / PHA;
  - FP1 AMP / PH;
  - RP1 AMP / PH;
  - SRAM ADDR;
  - anything else gives noise only.
- **Timing:** pulses every `PL_ON + PL_OFF` µs (0.05–2 s); `PL_CW` = Run
  runs continuously; `PL_SRC` = Run simulates a 10 Hz external trigger.
- **Refused writes:** `PL_ON`/`PL_OFF` below 1 µs and `SP_TB_LEN` outside
  1..8192 are refused, which puts the record in WRITE alarm. Use this to see
  how the GUI shows a refusal.

The other controls (filters, DDS, acquisition switches, menus) only hold
their values.

### Check

```bash
PARAS=/path/to/PARAS python3 ../Tests/check_llrfcontrol_pvs.py --sim
```

Expected: `PVs: 512/512 answer with the right type`, then, on each
station, RF on locks, pickup rotator +100° unlocks, and back locks:
`ALL PASS`. Without `--sim`, the same script checks the real IOCs.
