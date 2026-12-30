# Changelog

## [0.3.5] - 2026-12-30 (PARAS 5.11.0)

- The test and demo stand-ins for the LLRF board (`test_seqapp.py`,
  `seqApp/test/db/sim-board.db`) process their records once at start
  (`PINI YES`). PARAS 5.11.0 starts a record that was never processed as
  `UDF INVALID`, as EPICS does, and the engine rightly refuses INVALID
  inputs, so `rfon` waited for ever. Your own databases: give setpoints and
  read-backs that the sequencer uses `PINI YES` (or a device readback), as
  with EPICS.

## [0.3.4] - 2026-12-25 (PARAS 5.9.0)

- The run-control test's simulated board in `seqApp/test/db/`
  (`sim-board.db`, `sim-machine.db`), as PARAS 5.9.0 keeps every `.db` in a
  `db/` folder.

## [0.3.3] - 2026-12-25 (PARAS 5.8.0)

- `configure/` rules from PARAS 5.8.0 (`makeApp.py --update-rules`). With the
  PARAS 5.2.0–5.7.0 rules this TOP did not link (`cannot find -lparas-seq`:
  names starting `paras-` were taken for core libraries); PARAS 5.8.0 fixes
  that, and these rules need PARAS 5.8.0 or later.
- Board builds, when they come (step 3), use `make OS=FREERTOS BOARD=BZ10V2`
  like the other TOPs (`configure/CONFIG_SITE` describes it).

## [0.3.2] - 2026-12-23

### Fixed
- `make test` on CentOS 8 (Python 3.6): `test_pseq_draw.py` used
  `subprocess.run(capture_output=, text=)`, which need Python 3.7. All
  scripts (pseq-draw, the tests) now parse and run on Python 3.6.

## [0.3.1] - 2026-12-22

### Changed
- While no run is active, the next queued run is published in RUN:TREE:*
  with every step Pending (RUN:STATE IDLE, RUN:ID/SEQ the next run, RUN:MSG
  "<ID> <sequence> is next: Start runs it"), so the console shows its steps
  before Start instead of an empty tree.
- `break` and `clear` are allowed on that run before Start; its breakpoints
  stay at Start and are cleared when the run finishes (0.3.0 cleared them at
  Start, so they could only be set while running).
### Fixed
- `seqRunShow` right after `iocInit` could print an empty state (it read the
  copy the engine task had not yet published); it now reads the live state.

### Tests
- `test_seqrun.py`: 68 checks (the run shown before Start, breakpoints set
  before Start, cleared at the end).

## [0.3.0] - 2026-12-22

Run control: phase 2 of the RunManager design.

### Added
- Run sequences (`seq/*.json`): steps in groups, `for`/`in` repetition with
  `{R}`; step kinds machine (command and/or expect a state), wait (calc guard,
  held, timeout, warn_after), check, put (waits for the connection and the
  completion), delay, log; `on_error` pause, skip or stop. Checked when
  queued (unknown keys, durations, guards, machines that are not loaded,
  duplicate paths). `seq/linac-turn-on.json`, `seq/go-safe.json`.
- The runner, on the engine task after the machines: one run at a time from
  a queue; controls start, pause (a wait pauses at once), resume, step, skip,
  retry, break/clear PATH, from PATH, stop, each refused with the reason when
  not allowed (`RUN:CMDS` lists those allowed). Run IDs
  `<IDNAME>-YYYY-MM-DD-NN`.
- `seqRunSetup PREFIX IDNAME SEQDIR` (start-up script) and the "pseqRun"
  device support: `RUN:STATE ID SEQ MSG STEP GUARD CTRL CMDS BREAK
  TREE:PATH TREE:RESULT TREE:DUR TREE:MSG COUNTS LOG`, `QUEUE:ID SEQ MACROS
  WHO START STATE ADD REMOVE` (README "Runs"), as the ParasQt RunManager
  console (PARAS 5.5.3) reads them.
- Shell commands `seqRunShow`, `seqRun`.
- `test_seqrun.py` (62 checks) with a simulated board (`sim-board.db`,
  `sim-machine.db`: RF on gives field, LOCK locks, a calc counts the locks).
- `iocBoot/iocseq/st.cmd`: the operational machine and run control.
- `expandMacros()` in the loader API (macro expansion shared with sequences).

## [0.2.1] - 2026-12-22

### Added
- `seq/linac-op.json`, the operational machine of the linac (OFF, STANDBY,
  RF TURN-ON, RF READY, BEAM READY, BEAM ON, SAFE), for the ParasQt
  RunManager console's operational strip (PARAS 5.5.0). RF READY waits for
  `$(RF)LOCKED_COUNT >= $(NCAV)` held 2 s; any running state goes to SAFE
  when `$(MPS)PERMIT` drops; SAFE turns the beam enable off.

## [0.2.0] - 2026-12-22

Step 2 of the plan, phase 1 of the RunManager design: the Linux application.
Needs PARAS 5.4.0.

### Added
- `seqApp`, a PARAS IOC that runs state machines. `seqLoad FILE [MACROS]` in
  the start-up script (before `iocInit`) reads and checks a definition and
  makes the machine and its status records; a duplicate machine name or
  status prefix, or any loader error, stops the script. After `iocInit` the
  machines start; one engine task runs them all, with a tick
  (`PSEQ_TICK_MS`, default 10 ms) for `after` and `held`.
- PV access through the PARAS client: pvAccess, Secure PVA and Channel
  Access; `PSEQ_PROVIDER` (default `pva`) for names without `pva://` or
  `ca://`; `field` as a pvAccess structure path or a CA record field;
  monitor queue sizes passed to the server.
- "pseq" device support and the status records of each machine: STATE, CMD,
  CMDS, MSG, SINCE, TYPE, ENABLE, TRANS, DISC (README "Status records").
  STATE alarms MAJOR in a fault state, MINOR while disabled.
- Shell commands `seqShow`, `seqCmd`, `seqEnable`, `seqOverride`, `seqLog`.
- `iocBoot/iocseq/st.cmd`, an example start-up script; `seq/cav.json`, the
  cavity machine (OFF, SEL, LOCKED, FAULT).
- Engine: `Machine::allowedCommands()`; `command()` refuses at once, with
  the reason, a command the current state does not accept, or any command
  while connecting or disabled (design doc R3). The refusal is logged, sent
  to `MSG`, and returned as the failed PUT's message.
- Tests: `test_seqapp.py` (47 checks: start, refusals, commands, entry puts,
  calc `? :`, guards, `held`, enable, two machines independent, the board
  IOC lost and back, shell commands, load errors); SeqEngineTest 117 checks.

### Fixed
- A put failing in the fault state's own entry (the board gone) no longer
  re-enters the fault state again and again: the machine stays there, its
  remaining entry actions skipped, and a further failure while in it does
  not re-enter it either. `MSG` keeps the first cause (the disconnect).

## [0.1.0] - 2026-12-17

First release: step 1 of the design note "paras-sequencer: PVA state machine
for the site".

### Added
- `libparas-seq`: the state machine engine and the definition loader, written
  on the PARAS OSAL only (no OS calls), so the same sources build for Linux and
  the RTOS targets.
- Loader: JSON definitions with EPICS macros (`$(NAME)`, `$(NAME=default)`,
  `SEQ` from the macros, the environment or `SEQ:`); PVs with `pva://` and
  `ca://` choice, `field`, `monitor`, `queue` and `doc`; put (constant, string
  or calc), get, BSP call and log actions; guard (with `held`), `after` and
  `command` transitions; machine and state fault targets (`on_disconnect`,
  `on_put_failure`, `on_fault`). Guards in the EPICS calc syntax over PV
  names, mapped to the calc inputs A to L. Every error names the file, the
  state and the part.
- Engine: behaviour rules 1 to 23 of the design note: entry actions in order
  with put completion and timeouts; events queued during entry; transitions
  checked in order on every event with one consistent set of values; bad data
  (disconnected, no value, INVALID) never satisfies a guard; disconnects of
  the PVs a state uses; `after` and `held` on a monotonic clock; disable,
  enable, commands and override; start once the start state's PVs connect;
  queue overflow and loops between states go to `on_fault`; BSP calls with a
  time budget; a log of every transition with its trigger and the guard's
  values; `show()` for the shell.
- Settings from `PSEQ_*` environment variables.
- `tools/pseq-draw`: draws a definition (Graphviz DOT, SVG, PNG) and checks
  it; flags unreachable states and states with no way out.
- Tests (`make test`): SeqEngineTest (95 checks), SeqLoaderTest (71),
  test_pseq_draw.py (20). Line coverage: engine 93 %, loader 90 %.
- `seq/cav-turn-on.json`: the RF turn-on example of the design note.
