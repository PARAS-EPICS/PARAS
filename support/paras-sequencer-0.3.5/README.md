<p align="center"><img src="docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# paras-sequencer

State machines over EPICS process variables, on pvAccess with Channel Access
as an option: what the EPICS sequencer (SNL) does over CA, for PVA-only and
Secure PVA systems. A PARAS application: it changes nothing in the IOCs or the
protocols and talks to every IOC, PARAS or EPICS base, as a standard client.

It runs wherever the site needs it: as its own application on Linux, for
supervisory sequences across many IOCs, or as its own application on a board
(FreeRTOS), beside the board's IOC, for fast sequences that may call the board
support package directly.

The design, with every decision, is in the design note
"paras-sequencer: PVA state machine for the site". This README covers what is
built.

## Status: release 0.3.2 (step 2 of the plan, with run control)

| Step | Content | State |
|---|---|---|
| 1 | Engine, loader, `pseq-draw`, their tests | 0.1.0 |
| 2 | Linux application `seqApp`: PARAS client back end, status records, `seq*` shell commands, IOC tests | 0.2 |
| 2b | Run control in `seqApp`: sequences, the run queue, Start/Pause/Step/Skip/Breakpoint/Stop over RUN:/QUEUE: PVs (RunManager phase 2) | **this release** |
| 3 | Board build: the app beside a board IOC, BSP registry in the image, QEMU tests (needs the PARAS client ported to the OSAL) | |
| 4 | Bench on the BZ10V2 with the LLRF app | |
| 5 | Operator view in ParasQt, archiver and alarm configuration | |

Step 2 is phase 1 of the RunManager design ("Linux seqApp: status records,
pseq shell commands, the CMD and STATE PVs, JSON subsystem machines with
commands and refusals"); 0.3.0 adds its phase 2, run sequences and run
control, which the ParasQt RunManager console drives (PARAS 5.5.3).

## Build and test

`configure/RELEASE` names the PARAS tree (`PARAS = ...`, PARAS 5.4.0 or
later). Then:

```
make            # libparas-seq.a and bin/LINUX/seqApp
make test       # SeqEngineTest, SeqLoaderTest, test_pseq_draw.py, test_seqapp.py, test_seqrun.py
```

`test_seqapp.py` runs `seqApp` with two cavity machines against a PARAS soft
IOC standing in for the board (ports from `PSEQ_TEST_PORT_BASE`, default
21700).

## seqApp

A PARAS IOC that runs state machines. Its start-up script loads each machine
with `seqLoad` before `iocInit`, as an IOC loads records
(`iocBoot/iocseq/st.cmd`):

```
epicsEnvSet("SEQ", "RM:")
seqLoad("$(TOP)/seq/cav.json", "SEQ=$(SEQ),R=SB:")
seqLoad("$(TOP)/seq/cav.json", "SEQ=$(SEQ),R=M1R1:")
iocInit()
```

```
cd iocBoot/iocseq && ../../bin/LINUX/seqApp st.cmd
```

`seqLoad` reads and checks the definition (any error stops the script with
the loader's message) and makes the machine's status records. After
`iocInit` every machine searches its PVs and enters its start state once they
connect. One engine task runs all the machines, event by event; a tick
(`PSEQ_TICK_MS`) drives `after` and `held` timers.

The machines reach their PVs through the PARAS client: pvAccess, Secure PVA
(`EPICS_PVA_TLS_KEYCHAIN`) and Channel Access, with the usual `EPICS_PVA_*`
and `EPICS_CA_*` variables. The status records are served over pvAccess,
Secure PVA (`EPICS_PVAS_TLS_KEYCHAIN`) and, if PARAS base has it, Channel
Access.

### Status records

Under the machine's `status` prefix (`$(SEQ)<machine>:` by default; cav.json
uses `$(SEQ)CAV:$(R)`):

| PV | Record | Access | Content |
|---|---|---|---|
| `STATE` | stringin | read | Current state; MAJOR/STATE alarm in a fault state, MINOR/DISABLE while disabled |
| `CMD` | stringout | write | A command (`lock`). Refused when the current state has no transition on it: the put fails with the reason as its message, e.g. `lock not allowed in OFF` |
| `CMDS` | waveform of strings | read | Commands the current state accepts (empty while connecting or disabled) |
| `MSG` | stringin | read | Last message: a refusal, the reason for a fault, a `log` action |
| `SINCE` | stringin | read | Local time of the last state change |
| `TYPE` | stringin | read | `json <file>` |
| `ENABLE` | bo | read, write | `Enabled` / `Disabled`; follows the machine |
| `TRANS` | longin | read | Transitions since start |
| `DISC` | longin | read | PVs not connected |

A fault state is one that `on_disconnect`, `on_put_failure` or `on_fault`
names (machine-wide or for a state), or one entered through them.

Commands are checked when they arrive: the put fails at once if the machine
is connecting, disabled, or in a state that does not accept the command. A
command accepted just before the state changes is checked again against the
new state, and logged if it no longer applies.

### The operational machine

`seq/linac-op.json` is the operational state of the linac: OFF, STANDBY,
RF TURN-ON, RF READY, BEAM READY, BEAM ON, SAFE. Commands (`standby`,
`rf_on`, `beam_ready`, `beam_on`, `beam_off`, `go_safe`, `reset`) move it on.
RF TURN-ON becomes RF READY when `$(RF)LOCKED_COUNT` reaches `$(NCAV)` for
2 s, and every running state falls to SAFE when `$(MPS)PERMIT` drops:

```
seqLoad("$(TOP)/seq/linac-op.json", "SEQ=RM:,MPS=MPS:,RF=RF:,BEAM=BEAM:,NCAV=29")
```

Its status records are `RM:OP:STATE` etc.; the ParasQt RunManager console
shows it as its operational strip.

`CMDS` is served over pvAccess and Secure PVA only (PARAS does not serve
string waveforms over Channel Access yet).

### Runs

A run executes a sequence: steps that command the machines of this seqApp,
wait for PVs, check, put, delay and log. `seqRunSetup` in the start-up script
turns run control on:

```
seqRunSetup("$(SEQ)", "LINAC", "$(TOP)/seq")     # prefix, run ID name, sequence directory
```

While no run is active, the next run in the queue is shown in the `RUN:TREE`
records with every step Pending (RUN:STATE IDLE, RUN:MSG "... is next"), so
an operator sees the steps and can set breakpoints before Start. Breakpoints
belong to that run: they stay at Start and are cleared when it finishes.

Runs are queued by name (`QUEUE:ADD "linac-turn-on RESONATORS=SB M1R1"`, a
file `seq/linac-turn-on.json` with macros), get an ID `LINAC-2026-12-22-01`,
and run one at a time from the queue's head on Start. A sequence is checked
when it is queued; an error refuses the request with the loader's message.

```json
{ "sequence": "linac-turn-on",
  "steps": [
    { "group": "Init", "steps": [
      { "name": "Check MPS permit", "check": "permit == 1", "pvs": { "permit": "MPS:PERMIT" } },
      { "name": "Operational to RF TURN-ON", "machine": "linac-op", "command": "rf_on", "expect": "RF TURN-ON" },
      { "name": "Timing system on", "put": "TIM:RUN", "value": 1 } ]},
    { "group": "Resonators", "for": "R", "in": "$(RESONATORS=SB M1R1 M1R2)", "steps": [
      { "name": "rfon", "machine": "cav-{R}:", "command": "rfon", "expect": "SEL" },
      { "name": "wait AMPER", "wait": "amp > 0.18", "pvs": { "amp": "{R}:LLRF:AMPER" },
        "held": "2 s", "timeout": "20 s", "warn_after": "4 s" },
      { "name": "lock", "machine": "cav-{R}:", "command": "lock", "expect": "LOCKED" } ]}
  ]}
```

| Step | Keys | Done when | Default timeout |
|---|---|---|---|
| machine | `machine`, `command` and/or `expect` | the command is accepted and the machine is in `expect` (a fault state on the way, or a refusal, is an error) | 10 s |
| wait | `wait` (calc), `pvs`, `held` | the guard is true, held that long | 60 s |
| check | `check` (calc), `pvs` | the guard is true now (false: an error) | 5 s to connect |
| put | `put` (PV), `value` or `text` | the put completes | 10 s |
| delay | `delay` | the time has passed | |
| log | `log` | at once | |

Any step: `name`, `doc`, `timeout`, `warn_after` (a slower success is a
Warning), `on_error`: `pause` (default: the run pauses for the operator),
`skip` (a Warning, the run goes on) or `stop` (Fatal: the run stops). Groups
nest; `"for": "R", "in": "..."` repeats a group's steps with `{R}` replaced,
and the paths read `Resonators/M1R1/lock`.

Run control (`RUN:CTRL`, or `seqRun` in the shell): `start`, `break`/`clear`
(also before Start, on the run shown), `pause` (a wait
or delay pauses at once and starts again on resume; other steps finish
first), `resume`, `step` (one step, then pause), `skip`, `retry` (the step
that failed), `break PATH`, `clear PATH`, `from PATH` (steps in between are
Skipped), `stop`. Each is refused, with the reason, when the run's state does
not allow it; `RUN:CMDS` lists those allowed now. After an error only
`retry`, `skip`, `from` and `stop` are offered.

Run records (macro `P`, the prefix):

| PV | Content |
|---|---|
| `RUN:STATE` | IDLE, RUNNING, PAUSED, DONE, STOPPED, FAILED |
| `RUN:ID`, `RUN:SEQ`, `RUN:MSG` | the run, its sequence, the last message |
| `RUN:STEP`, `RUN:GUARD` | the current step's path; what it waits for, with values and time held |
| `RUN:CTRL` | write a control word |
| `RUN:CMDS`, `RUN:BREAK` | controls allowed now; breakpoints |
| `RUN:TREE:PATH`, `:RESULT`, `:DUR`, `:MSG` | one element per step: Pending, Running, Paused, Success, Skipped, Warning, Error, Fatal |
| `RUN:COUNTS` | success, skipped, warning, error, fatal |
| `RUN:LOG` | the last 64 log lines |
| `QUEUE:ID`, `:SEQ`, `:MACROS`, `:WHO`, `:START`, `:STATE` | the queue; `QUEUE:ADD`, `QUEUE:REMOVE` write |

`seq/linac-turn-on.json` and `seq/go-safe.json` are the examples; the ParasQt
RunManager console's `demo/` runs them against a simulated board.

### Shell commands

| Command | |
|---|---|
| `seqLoad FILE [MACROS]` | Load a machine (start-up script, before `iocInit` only) |
| `seqShow [machine]` | List the machines; or one machine: state, PVs and values, the guards of the current state and whether each is true now, commands allowed, connections, last log lines |
| `seqCmd machine command` | Send a command (refused as from `CMD`) |
| `seqEnable machine 0\|1` | Disable or enable a machine |
| `seqOverride machine state [who]` | Force a machine into a state (its entry actions run); logged with who |
| `seqLog machine [lines]` | The machine's log: every transition with its trigger and the guard's values, refusals, faults |
| `seqRunSetup PREFIX IDNAME SEQDIR` | Run control on (start-up script, before `iocInit`) |
| `seqRunShow` | The run: state, steps with results and times, breakpoints, the queue |
| `seqRun start\|pause\|...\| add SEQ [MACROS] \| remove ID` | Run control and the queue, as `RUN:CTRL`, `QUEUE:ADD`, `QUEUE:REMOVE` |

The engine and the loader are written on the OSAL only (they pass the
`check-osal` rule of PARAS), so the same sources build for the RTOS targets in
step 3.

## A definition

One JSON file per machine; EPICS macros as in `dbLoadRecords`. The example in
`seq/cav-turn-on.json` is the RF turn-on of the design note:

```json
{
  "machine": "$(NAME)-turn-on",
  "status": "$(SEQ)$(NAME):",
  "start": "idle",
  "pvs": {
    "ready": { "pv": "$(P)READY",   "monitor": true },
    "amp":   { "pv": "$(P)AMP_AVG", "monitor": true },
    "sp":    { "pv": "$(P)AMP_SP" },
    "run":   { "pv": "$(P)RUN" },
    "vac":   { "pv": "ca://$(VAC=VAC:CAV1:)OK", "monitor": true }
  },
  "states": {
    "idle":  { "when": [ { "guard": "ready && vac", "to": "ramp" } ] },
    "ramp":  { "entry": [ { "put": "run", "value": 1 }, { "put": "sp", "value": 0.2 } ],
               "when":  [ { "guard": "!vac", "to": "fault" },
                          { "guard": "amp > 0.9*0.2", "held": "2 s", "to": "on" },
                          { "after": "30 s", "to": "fault" } ] },
    "on":    { "when": [ { "guard": "!vac || !ready", "to": "fault" } ] },
    "fault": { "entry": [ { "put": "run", "value": 0 } ],
               "when":  [ { "command": "reset", "to": "idle" } ] }
  },
  "on_disconnect": "fault",
  "on_put_failure": "fault"
}
```

| Key | Meaning |
|---|---|
| `machine`, `doc` | Name (unique in the application) and a description |
| `status` | Prefix of the status PVs; default `$(SEQ)<machine>:` |
| `start` | The state entered once the start state's PVs connect |
| `pvs` | Short names: `pv` (with `pva://` or `ca://` to choose), `field`, `monitor`, `queue`, `doc`; or just the PV name |
| `states` | In file order: `entry` actions, `when` transitions, `on_disconnect`, `on_put_failure`, `doc` |
| `on_disconnect`, `on_put_failure` | Machine-wide fault targets; a state may override them |
| `on_fault` | Target for a full event queue or a loop between states; default `on_put_failure` |

Actions: `{"put": n, "value": v}` (number, true/false or string), `{"put": n,
"calc": "expr"}`, with `"wait": false` and `"timeout"`; `{"get": n}`;
`{"call": "function", "args": [..]}` (a registered BSP function, with a time
budget); `{"log": "text"}`.

Transitions, checked in order, first true wins: `{"guard": "expr", "to": s}`
with optional `"held": "2 s"`; `{"after": "30 s", "to": s}`;
`{"command": "reset", "to": s}`.

Guards use the EPICS calc syntax over the PV names (at most 12 names, the calc
inputs A to L). A guard whose PV is disconnected, has no value yet or is
INVALID is false. Times are `"500 ms"`, `"2 s"`, `"1 min"`, `"1 h"` or a
number of seconds.

`SEQ`, the application's PV prefix, comes from the macros, else the
environment variable `SEQ`, else `SEQ:`.

The loader refuses any file with an error naming the file, the state and the
part: unknown keys, PV names or states, guards that do not compile or use an
unmonitored PV, missing fault targets, unregistered BSP functions, undefined
macros.

## Settings (environment)

| Variable | Default | Meaning |
|---|---|---|
| `PSEQ_PUT_TIMEOUT_MS` | 10000 | Put and get completion timeout, unless the action sets `timeout` |
| `PSEQ_CALL_BUDGET_US` | 1000 | BSP call time budget, unless the call sets `timeout` |
| `PSEQ_CONNECT_TIMEOUT_MS` | 5000 | Start state's PVs must connect within this, else `on_disconnect` |
| `PSEQ_QUEUE` | 1000 | Events a machine may hold before a queue fault |
| `PSEQ_MONITOR_QUEUE` | 10 | Monitor queue size for PVs without `queue` |
| `PSEQ_MAX_TRANSITIONS` | 100 | Transitions per second that count as a loop |
| `PSEQ_TICK_MS` | 10 | seqApp: timer resolution of `after` and `held` (1 to 1000) |
| `PSEQ_PROVIDER` | pva | seqApp: protocol of a PV without `pva://` or `ca://` |

A PV's `field` is a path in the pvAccess structure (`alarm.severity`,
`display.limitHigh`); with Channel Access, a record field (`HIHI`), reached as
the channel `NAME.FIELD`.

`PSEQ_PRIORITY` (the engine task) comes with the board build in step 3; the
BZ10V2 defaults are 40 and a 1 ms tick.

## pseq-draw

```
tools/pseq-draw seq/cav-turn-on.json "P=LLRF:CAV1:,NAME=cav1" -o cav-turn-on.svg
tools/pseq-draw seq/cav-turn-on.json "P=LLRF:CAV1:,NAME=cav1" --check
```

Draws each state with its entry actions and `doc` text, each transition with
its trigger and its order, fault paths dashed, and flags unreachable states
and states with no way out. Writes `.dot` (no Graphviz needed), `.svg` or
`.png` (needs the `dot` program). Python 3, no other packages.

## Not yet

- The operator's x509 identity in the log of each command and run control
  (R7): the PARAS IOC does not yet tell device support who wrote a record;
  the log says "a console".
- A check of sequence files outside seqApp (`pseq-draw` checks machines;
  sequences are checked when queued).
- The board build (step 3).

## Layout

```
seqApp/src/SeqDefinition.h   a loaded definition
seqApp/src/SeqLoader.*       JSON, macros, checks, guard compilation
seqApp/src/SeqEngine.*       the engine: behaviour rules 1 to 24, commands and refusals
seqApp/src/SeqClientBackend.* the engine's PVs through the PARAS client
seqApp/src/SeqService.*      seqApp: the machines, the engine task, what they publish
seqApp/src/DevSeq.*          "pseq" device support: the status records
seqApp/src/seqModule.cpp     the module: device support, seqLoad, shell commands
seqApp/src/seqMain.cpp       the seqApp program
seqApp/test/                 SeqEngineTest, SeqLoaderTest, test_pseq_draw.py, test_seqapp.py
seqApp/src/SeqRun.*          run sequences: loader and runner (queue, controls)
seqApp/src/DevRun.*          "pseqRun" device support: the run records
seq/                         machines: cav-turn-on.json, cav.json, linac-op.json;
                             sequences: linac-turn-on.json, go-safe.json
iocBoot/iocseq/st.cmd        an example start-up script
tools/pseq-draw              the drawing and checking tool
```
