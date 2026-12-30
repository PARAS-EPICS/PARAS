<img src="../../Core/images/paras-icon-64.png" alt="PARAS" height="48">

# RunManager console

The operator console of the PARAS RunManager: one window with the operational
state, the subsystem machines, the run as a tree with a debugger, the run
queue and the results. It only reads and writes PVs of the seqApp
(paras-sequencer), so any number of consoles can watch and command the same
run, and closing a console never affects a run.

```
+-----------------------------------------------------------------------------+
| RunManager  LINAC   LINAC-2026-12-22-01 · linac-turn-on   console  TLS ... |
| OPERATIONAL  [OFF][STANDBY][RF TURN-ON][RF READY][BEAM READY][BEAM ON] Safe |
| > Start  || Pause  > Resume  Step  >> Skip  Retry  * Breakpoint  From  Stop |
| SEQUENCE                         | SUBSYSTEMS  [SB][M1R1][M1R2] ...          |
|  Init                            | MACHINE  state, since, type, message,     |
|   ✓ Check MPS permit             |          commands now, command line,      |
|  Resonators                      |          enabled                          |
|   SB  ✓ rfon  ⚠ wait  ✓ lock     | CURRENT STEP  step, what it waits for     |
|   M1R1  ✓ rfon  ❚❚ wait ...      |                                           |
| RUN QUEUE  run, sequence, ...    | RESULTS  counts, last log lines           |
+-----------------------------------------------------------------------------+
```

## Build

With Qt 5.15 or Qt 6, from the paras-apps package:

```
mkdir -p build && cd build                       # in the paras-apps package
qmake ../paras-apps.pro && make -j"$(nproc)"      # PARAS: configure/RELEASE.pri     # lib/ first, then every app
make sub-Apps-RunManager-RunManager-pro             # or only this app (and its libraries)
```

## Run

```
RunManager --config runmanager.ini
```

Without `--config` it reads `runmanager.ini` from the working directory, then
from the directory of the program. The PVs are reached with the usual
`EPICS_PVA_*` variables. With `EPICS_PVA_TLS_KEYCHAIN` set the console talks
Secure PVA: the title bar shows the identity, and every command carries it.
Without it, the title bar says the console is not signed in.

## What it shows and sends

| Area | Reads | Sends |
|---|---|---|
| Title bar | the client's TLS identity, `RUN:ID`, `RUN:SEQ`, clock | |
| Operational strip | `<operational>STATE` (chip lit), `CMDS`, `MSG` | a button per command allowed now (`standby`, `rf_on`, ...) and Go to Safe (`safeCommand`), each after a confirmation, to `<operational>CMD` |
| Run toolbar | `RUN:STATE`, `RUN:CMDS` (buttons enabled), `RUN:MSG` | `RUN:CTRL`: `start` `pause` `resume` `step` `skip` `retry` `stop`, `break <path>` / `clear <path>`, `from <path>`. Skip, Run from here and Stop ask first |
| Sequence tree | `RUN:TREE:PATH`, `:RESULT`, `:DUR`, `:MSG`; `RUN:STEP` lit (red while paused); `RUN:BREAK` marked ● | |
| Subsystems | each machine's `STATE` and its alarm (green, yellow, red, magenta; grey not connected) | |
| Machine (the selected tile) | `STATE` `SINCE` `TYPE` `MSG` `CMDS` `ENABLE` | a button per command allowed now, any command from the command line, `ENABLE` (disabling asks first). A refusal shows its reason: "lock not allowed in OFF" |
| Current step | `RUN:STEP`, `RUN:GUARD` | |
| Run queue | `QUEUE:ID` `SEQ` `MACROS` `WHO` `START` `STATE` | `QUEUE:ADD` "sequence macros", `QUEUE:REMOVE` id |
| Results | `RUN:COUNTS` (success, skipped, warning, error, fatal), `RUN:LOG` | |

Go to Safe is an operator convenience, not an emergency stop: those stay
hard-wired.

## The run PVs

The seqApp serves them when its start-up script has `seqRunSetup`
(paras-sequencer 0.3.0 or later); without it the console says "run control
not available", and everything else works. They are under the seqApp's
`$(SEQ)` (`prefix` in the settings):

| PV | Type | Access | Content |
|---|---|---|---|
| `RUN:STATE` | stringin | read | IDLE, RUNNING, PAUSED, DONE, STOPPED, FAILED |
| `RUN:ID`, `RUN:SEQ` | stringin | read | Run ID (LINAC-2026-12-22-01), sequence name |
| `RUN:CTRL` | stringout | write | Control word (above); refused with the reason when not allowed |
| `RUN:CMDS` | waveform of strings | read | Control words allowed now |
| `RUN:MSG` | stringin | read | Last message (a refusal, why the run paused) |
| `RUN:STEP` | stringin | read | Path of the current step: `Resonators/M1R1/lock` |
| `RUN:GUARD` | stringin | read | What the step waits for, with the live value and time held |
| `RUN:BREAK` | waveform of strings | read | Step paths with a breakpoint |
| `RUN:TREE:PATH`, `:RESULT`, `:DUR`, `:MSG` | waveforms of strings | read | One element per step, in order: path; Pending, Running, Paused, Success, Skipped, Warning, Error, Fatal; duration; message |
| `RUN:COUNTS` | waveform of doubles | read | Success, skipped, warning, error, fatal |
| `RUN:LOG` | waveform of strings | read | Latest log lines |
| `QUEUE:ID`, `:SEQ`, `:MACROS`, `:WHO`, `:START`, `:STATE` | waveforms of strings | read | One element per queued run |
| `QUEUE:ADD`, `QUEUE:REMOVE` | stringout | write | "sequence macros"; a run ID |

The step tree and the queue are parallel string columns rather than the
NTTable of the design document. They are served by plain PARAS records
(waveforms of strings, PARAS 5.4.0) over pvAccess and Secure PVA, and read
with `paras-pvget` like any PV.

## Settings

`runmanager.ini`:

```
[RunManager]
title=LINAC
prefix=RM:                        the seqApp's $(SEQ)
operational=RM:OP:                status prefix of the operational machine
operationalStates=OFF, STANDBY, RF TURN-ON, RF READY, BEAM READY, BEAM ON
safeCommand=go_safe
provider=pva                      pva (default) or ca; PARAS_CLIENT_PROVIDER wins
sequences=linac-startup, linac-turn-on, go-safe       offered when queueing a run

[Subsystems]
groups=RF, Vacuum                 shown in this order
RF=RM:CAV:SB:, RM:CAV:M1R1:, RM:CAV:M1R2:
Vacuum=RM:VAC:
```

A machine is named by its status prefix (the seqApp's `status`, e.g.
`$(SEQ)CAV:$(R)`); the tile shows it without `prefix` and the last colon.

## Demo on one PC

`demo/` has a simulated board (RF on gives field, LOCK locks, a calc counts
the locked resonators) and a seqApp start-up script with the operational
machine, three cavity machines (SB, M1R1, M1R2) and run control. Runs are
real: sequences `linac-turn-on` and `go-safe` from paras-sequencer `seq/`.
`P` is the PARAS tree, `PSEQ` the paras-sequencer TOP (0.3.0 or later),
`APPS` the paras-apps package:

```
cd ~/paras/paras-site                 # the PARAS site; then:
export PSEQ=$(ls -d $PWD/support/paras-sequencer-* | sort -V | tail -1) APPS=$PWD/extensions/paras-apps-1.1.1
make -C $APPS/sims                    # once: simioc and the demo machine's db
cd $APPS/sims/iocBoot/iocrunmanager

# 1. the simulated board (port 5075)
EPICS_PVA_SERVER_PORT=5075 EPICS_PVA_BROADCAST_PORT=5076 ../../bin/LINUX/simioc st.cmd

# 2. seqApp (port 5095), searching the board
EPICS_PVA_SERVER_PORT=5095 EPICS_PVA_BROADCAST_PORT=5096 \
EPICS_PVA_ADDR_LIST=127.0.0.1:5076 EPICS_PVA_AUTO_ADDR_LIST=NO $PSEQ/bin/LINUX/seqApp seqapp.cmd

# 3. the console, searching seqApp
EPICS_PVA_ADDR_LIST=127.0.0.1:5096 EPICS_PVA_AUTO_ADDR_LIST=NO \
  $APPS/bin/RunManager --config $APPS/Apps/RunManager/runmanager-demo.ini
```

Then, in the console:

- Queue a run... -> `linac-turn-on`, OK; Start. The tree fills and runs:
  the operational strip goes STANDBY, RF TURN-ON; each resonator rfon, wait
  AMPER (2 s), lock; the tiles turn LOCKED; RF READY lights; the run is DONE.
- Queue a run: its steps appear in the tree (all Pending) before Start.
  Select a step (e.g. Resonators/M1R2/rfon) and press Breakpoint, before
  Start or during the run: the run pauses there; Step, Resume, Skip, Run
  from here, Stop. Breakpoints are cleared when the run finishes.
  (Needs paras-sequencer 0.3.1; with nothing queued the tree shows a hint.)
- Queue `go-safe` and Start: SAFE, the resonators off. `reset` (strip) back
  to OFF before the next `linac-turn-on`.
- An error: with the permit off (`EPICS_PVA_ADDR_LIST=127.0.0.1:5076
  EPICS_PVA_AUTO_ADDR_LIST=NO $P/bin/LINUX/paras-pvput MPS:PERMIT 0`) the
  run pauses at Check MPS permit with Error; Resume is refused; put the permit
  back to 1 and press Retry.

## Checks

- `Tests/check_runmanager_pvs.py PARAS PSEQ`: the PV side without Qt. It
  starts the demo and checks every PV the console uses, the way the console
  uses it (86 checks).
- `Tests/check_runmanager.sh PARAS`: compiles the console and
  ParasPVManager against `Tests/qtstub`, a stand-in with Qt's signatures, on
  hosts without Qt. It is a compile check only; build with qmake against Qt
  to run the console.
