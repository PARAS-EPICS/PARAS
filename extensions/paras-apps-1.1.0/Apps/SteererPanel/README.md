# SteererPanel 1.0.0: two PSC232 steerers on ParasQt

Operator panel for an X/Y pair of Delta PSC232 steerer supplies (`test.db`,
`steerer.proto`), built on the PARAS native client through ParasQt 1.2.0.

```
 ┌ Steerer X (STEERX) ───────────────┐ ┌ Steerer Y (STEERY) ───────────────┐
 │ Setpoint          2.7500 A        │ │ Setpoint          1.2500 A        │
 │ Measured current  2.7500 A        │ │ Measured current  1.2500 A        │
 │ Measured voltage  2.75   V        │ │ Measured voltage  1.25   V        │
 │ Output            ON              │ │ Output            ON              │
 │ New setpoint [________] [Set]     │ │ New setpoint [________] [Set]     │
 │ [Output ON]  [Output OFF]         │ │ [Output ON]  [Output OFF]         │
 └───────────────────────────────────┘ └───────────────────────────────────┘
 ┌ Keyboard steering ───────────────────────────────────────────────────────┐
 │ [ ] Armed   keys do nothing                Step [100 mA ▾] [STOP (Esc)]   │
 │ Z / X: X down / up     . / /: Y down / up     hold two keys to move both  │
 │ READY | X 2.7500 A   Y 1.2500 A                                           │
 └──────────────────────────────────────────────────────────────────────────┘
```

## What it does

| Part | PVs (per axis, `<prefix>:...`) | Notes |
|---|---|---|
| Setpoint display | `SetI_con` | shown in A (`countsPerAmp`) |
| Measured current / voltage | `Measure_I`, `Measure_V` | A, V |
| Output status | `GetPS_ONOFF` | refreshed after each ON/OFF command (see below) |
| Typed setpoint | writes `SetI_con` | validated against `minA`..`maxA`; asks first if the change is larger than `confirmJumpA` |
| Output ON / OFF | writes `SetPS_ONOFF` | `onValue` / `offValue`; OFF asks first |
| Keyboard steering | `SetI_con` (command and jog base) | `ParasMultiKeyWidget`; Z/X for X, `.`/`/` for Y, two keys together move both |

Keyboard steering is **off until "Armed" is ticked**. Esc (anywhere in the
application) or STOP ends a jog and disarms. The arm switch, step selector and
STOP button never take keyboard focus, so they cannot swallow a key release.
Typing into a setpoint field never steers. A jog stops when the window loses
focus, a PV disconnects, a put fails or does not complete in `writeTimeoutMs`,
and the widget refuses to move an axis whose setpoint is outside its limits.

The jog base is `SetI_con`, because `test.db` loads it from the supply when the
IOC starts (`ReadI_con` -> `SendI_con1`). Tested on a PARAS IOC with the PSC232
simulator: with the supply already at 2.5 A, `SetI_con` came up at 2.5 and the
IOC only rewrote the same 2.5 A.

## Build

The panel is built with the rest of the paras-apps package:

```bash
mkdir -p build && cd build                       # in the paras-apps package
qmake ../paras-apps.pro && make -j"$(nproc)"      # PARAS: configure/RELEASE.pri
../bin/SteererPanel --config ../Apps/SteererPanel/steerer.ini
```

A client built with CA is needed for the output-status refresh (below).

## Settings (`steerer.ini`)

| Key | Default | Meaning |
|---|---|---|
| `general/pvPrefix` | `pva://` | protocol prefix for every PV |
| `general/countsPerAmp` | `1` | `SetI_con` counts per A. **PARAS IOC: 1. EPICS StreamDevice IOC: 6553.6.** |
| `general/stepsA` | `0.01, 0.1, 1` | jog step choices (A); `defaultStep` is the index selected at start |
| `general/coalesceMs`, `repeatMs`, `writeTimeoutMs` | 40, 200, 3000 | keypad timing |
| `general/armedAtStart` | `false` | keep it false for operation |
| `x/prefix`, `y/prefix` | `STEERX`, `STEERY` | the `$(USER)` of each `test.db` instance |
| `minA`, `maxA` | 0, 10 | limits for typed and jogged setpoints |
| `confirmJumpA` | 1 | typed changes larger than this ask for confirmation |
| `onValue`, `offValue` | 0, 1 | `test.db` (`ZNAM "ON"`): 0 = ON. `delta_psc232_soft.db`: 1 = ON |
| `refreshStatus`, `statusRefreshPV` | true, empty | see "Output status" |

`steerer-soft.ini` is the same for `delta_psc232_soft.db` (empty `pvPrefix`,
ON = 1, no status refresh).

### countsPerAmp: check it before using a powered supply

`test.db` declares `SetI_con` with `ASLO 6553.6`, `EGU BIT`, `DRVH 65536`
(65536 BIT = 10 A). On **PARAS**, stream support does not apply ASLO to `%f`
values: `SetI_con` reads and writes **amperes** (supply at 2.5 A -> `SetI_con`
2.5), so `countsPerAmp=1`, and the DB's `DRVH 65536` is then no limit at all:
the panel's `maxA` is the limit. On an **EPICS StreamDevice** IOC the value is
expected in BIT (2.5 A -> 16384): `countsPerAmp=6553.6`. Confirm with
`caget <prefix>:SetI_con` while the supply is at a known current.

## Output status

In `test.db`, `SetPS_ONOFF` has two `FLNK` fields; the second
(`Measure_I`) replaces the first (`GetPS_ONOFF`), so `GetPS_ONOFF` is only read
at IOC start and keeps showing the start-up state. The panel therefore
processes `GetPS_ONOFF` after each power command, through
`ca://<prefix>:GetPS_ONOFF.PROC` (PARAS serves record field channels over CA
only). Better: fix the database and set `refreshStatus=false`:

```
record (bo, $(USER):SetPS_ONOFF) { ... field(FLNK, "$(USER):GetPS_ONOFF") }
record (bi, $(USER):GetPS_ONOFF) { ... field(FLNK, "$(USER):Measure_I") }
```

## Other test.db findings (PARAS 4.7.0 + simulator)

1. `All:Set_Ranges_Steerer` has no `$(USER)` prefix: loading `test.db` per
   axis defines it twice (EPICS merges silently, PARAS refuses). Move it to a
   file loaded once.
2. `GetDI__NUM_REVFWD` is an `mbbiDirect` with stream support, which PARAS
   4.7.0 does not have (a `longin` works).
3. `read_DI_NUM`: `@mismatch { in "%*s"}` has no `;` before `}`; PARAS refuses
   it. Write `@mismatch { in "%*s"; }`.
4. `SendI_con` writes `DOL0 "closed_loop"` / `DOL1 "supervisory"`, and
   `Set_seq` writes `DOL1 "OFF"` / `DOL3 "ON"`: string constants in `DOL` are
   taken as record names, not values. `Set_seq` is the polarity change (output
   OFF, switch relay, output ON); with these links it does not switch the output
   off before the relay moves. Use the numbers: `OMSL` closed_loop = 1,
   supervisory = 0; `SetPS_ONOFF` ON = 0, OFF = 1.
5. `Incr_SetI` / `Decr_SetI` are `calc` records: they compute a new setpoint
   but never write it to `SetI_con`. The panel does not use them.

## Verification status

The sources were syntax-checked against stub Qt headers and the PARAS 4.7.0
client headers; they have **not** been compiled with Qt or run. The PVs, write
paths, on/off values, CA `.PROC` refresh and start-up behaviour were checked on
a PARAS 4.7.0 IOC running `test.db` (two instances) against the PSC232
simulator. Run the safe test sequence in the ParasQt README (soft IOC or
simulator first) before connecting powered supplies.
