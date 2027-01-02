<p align="center"><img src="../../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# LLRF PVs driven by the Python cavity model as a PVA client

No LLRF device support and no driver: the IOC serves Soft Channel records with
the same names as `llrf_controller.db`, and `tools/llrf_pv_sim.py` reads the
setpoints, applies the cavity equations and writes the results back over PVA.
GUIs and `pvxget` see the usual `LLRF:CAV01:*` PVs.

```
 GUI / pvxget ──PVA──► PARAS IOC (llrf_controller_soft.db, Soft Channel)
                            ▲  reads SP:*, CTRL:*      writes RB:*, STAT:*, WF:*
                            └──── PVA ──── tools/llrf_pv_sim.py (cavity equations)
```

## Run

```
./build/FREERTOS/PVAServerDemo Demo/LLRFController/db/llrf_controller_soft.db build/FREERTOS/parasSupport.dbd
python3 tools/llrf_pv_sim.py                  # needs numpy and p4p
```

The simulator finds the IOC over TCP (`--name-servers`, default
`127.0.0.1:5075`, or `EPICS_PVA_NAME_SERVERS`), so it works with the IOC in the
FreeRTOS POSIX simulator on the same host. All cavity options of
`llrf_cavity_sim.py` apply (`--ql`, `--beam-load`, `--detune-hz`, ...);
`--rate` is pulses per second (default 5).

Operate exactly as with the other databases:

```
pvxput LLRF:CAV01:CTRL:RF_ON 1
pvxput LLRF:CAV01:CTRL:ENABLE 1        # closed loop: 100 %, ~565 kW, Locked
pvxput LLRF:CAV01:SP:DETUNE -25000     # interlock trips after 3 pulses
pvxput LLRF:CAV01:SP:DETUNE 0
pvxput LLRF:CAV01:CTRL:RESET 1         # clears it; RESET returns to Idle
```

## Each pulse

1. Read `CTRL:ENABLE`, `CTRL:RF_ON`, `CTRL:RESET`, `SP:AMPL` (%), `SP:PHASE`,
   `SP:PHASE_ROT` (deg), `SP:DETUNE` (Hz), `DIAG:WAVE_DIVIDER`.
2. Run one pulse of the model (`tools/llrf_cavity_sim.py`, see `README_NET.md`
   section 4 for the equations).
3. Write `RB:AMPL` (%), `RB:PHASE` (deg), `RB:FWD_PWR`, `RB:REFL_PWR` (kW),
   `RB:PICKUP_PWR` (W), `RB:DETUNE` (Hz), `STAT:LOCKED`, `STAT:INTERLOCK`,
   `STAT:HEARTBEAT`, `STAT:SEQUENCE`, `STAT:IRQ_COUNT`, `STAT:OVERRUNS`
   (pulses the model ran late), `STAT:FPGA_VERSION`, `DIAG:FRAMES`,
   `DIAG:WAVE_DIVIDER_RB`, and every `WAVE_DIVIDER` pulses `WF:PICKUP`,
   `WF:FWD`, `WF:REFL`, `WF:REF` (4096 ADC counts each).

All writes of one pulse go out in parallel. The IOC applies the value alarms
(ai HIGH/HIHI, bo ZSV/OSV) and time-stamps each value when it is written.

## Differences from llrf_controller.db

- Readbacks are records a client may write: `ai`, `longin`, `waveform`, and
  `bo` for `STAT:LOCKED` / `STAT:INTERLOCK` (PARAS refuses client puts to
  `bi`). Do not write them by hand while the simulator runs.
- No `ND:*` NTNDArrays: a client cannot write an `ndarray` record. The `WF:*`
  waveforms carry the same samples.
- `LAT:*` and `DIAG:MISSED_IRQ` are placeholders (0): latency belongs to the
  device-support path, which this setup does not use.
- Powers in kW, tuner range ±50 kHz, as in `llrf_controller_net.db`.
- Time stamps are the time of the write, not of a frame interrupt, so the
  readbacks of one pulse differ by the write time (milliseconds).

Use `llrf_controller_net.db` (`README_NET.md`) to exercise the real
device-support path, or `llrf_controller.db` for the built-in C++ simulator.
