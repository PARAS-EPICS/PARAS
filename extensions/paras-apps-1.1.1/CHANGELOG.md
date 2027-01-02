<p align="center"><img src="docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# paras-apps changelog

Versions follow semver: a new application or option is a minor version, a fix
a patch version. paras-apps names the PARAS it needs (`PARAS_MIN_VERSION` in
`configure/CONFIG.pri`); PARAS versions no longer change with the applications.

## 1.1.1 — 2026-12-30

- Needs PARAS 5.11.0 for the RunManager demo as it is: the stand-in records
  of `sims/softApp/Db/runmanager_board.db` and `runmanager_machine.db` are
  processed at start (`PINI YES`). PARAS 5.11.0 starts a never-processed
  record as `UDF INVALID`, as EPICS does; the sequencer refuses INVALID
  inputs, so the demo run stalled at its first step
  (`Tests/check_runmanager_pvs.py`: 5 of 94 failed).
- Linac slider panel (`ParasQt/Linac/AnalogControl`): continuous up/down
  stops at the drive limits DRVH/DRVL (HOPR/LOPR when the record has none)
  and a step never goes past them; it stopped at HOPR/LOPR before.

## 1.1.0 — 2026-12-25

* **`sims/`: every simulator in one PARAS TOP**, one IOC per GUI, built by
  one `make -C sims` (PARAS from `configure/RELEASE.pri`):
  `iocllrfsim` (LlrfControl; was `Apps/LlrfControl/demo`), `ioctifrlinac`,
  `ioclehipa`, `iocrfcontrol` (RFControlOperator), `iocsteerer`
  (SteererPanel), `iocsys9100` (MultiKeyDemo), `iocrunmanager` (RunManager,
  with paras-sequencer's seqApp; was `Apps/RunManager/demo`).
  * `llrfsim` (the LLRF board simulator) and `simioc`, a records-only soft
    IOC for the others (they ran on PARAS's demo servers before).
  * `tifrlinac_sim.db` and `lehipa_sim.db` are generated at build time from
    `Apps/TIFRLinac/tifrlinac.ini` and `Apps/LEHIPA/config`, so they always
    match the GUIs (the generators were `Apps/*/sim/make_sim_db.py`).
  * The supply databases (were `Tests/PARAS_SoftIOC_DB`, and its zip),
    `llrf_controller_soft.db` and the RunManager demo machine moved to
    `sims/softApp/Db`; `runmanager-demo.ini` is now `Apps/RunManager/`.
  * `asyn2paras.py` is in `sims/tools`; `check_llrfcontrol_pvs.py` in `Tests/`.
* Build rules of the simulators from PARAS 5.8.0 (`make OS=FREERTOS BOARD=...`
  convention; a TOP library named `paras-*` links from the TOP).
* READMEs (main, Tests, every app with a simulator) use the new places.
* Tested on PARAS 5.8.0: every simulator starts and serves its records;
  `check_llrfcontrol_pvs.py --sim` ALL PASS, `check_runmanager_pvs.py` PASS
  (94 checks), GUI test ALL PASS.

## 1.0.0 — 2026-12-24

First release as a package of its own. Until now the applications and
libraries were `tools/ParasQt` in PARAS (last in PARAS 5.6.4, whose
LlrfControl, RunManager, RFControl and other applications are unchanged here
apart from what is listed below).

* **One package, built on PARAS.** `configure/RELEASE.pri` names PARAS (a
  source tree or an install, 5.6.4 or later); qmake checks its client
  library and version. Every program links `$PARAS/lib/LINUX/libparas-client.a`
  and `libparas-core.a` (before: `build/LINUX/libParasClient.a` of the tree
  around it).
* **`lib/` and `bin/`.** The ParasQt libraries are built into `lib/`
  (`libParasQtCore.a`, `libParasQtLinac.a`), every program into `bin/`,
  from a build folder anywhere. Top-level `paras-apps.pro` builds the
  libraries first, then the applications in parallel (no `ordered`).
* **`tools/deploy.sh`**: copies the programs, one folder each with their
  configuration, plus the Qt libraries and plugins they use into one folder
  that runs on Linux machines without Qt (run path `$ORIGIN/../lib`,
  `qt.conf` per program). Writes the licence texts of everything bundled to
  `notices/`, where the PARAS badge's licence dialog shows them, and the
  glibc version needed to `README.txt`. `--operator` deploys LlrfControl's
  operator build with `llrfcontrol.bin` only; `--no-qt` skips Qt.
* `ParasAnalogControlWidget`, `ParasDigitalControlWidget` and
  `ParasPhaseControlWidget` are now in `libParasQtCore` (RFControlOperator
  compiled them itself). RFControlOperator is built by default.
* MasarViewer is built only when paras-archiver's client library exists
  (qmake says so otherwise), so a missing paras-archiver no longer stops the
  build of the other applications.
* The soft IOCs (`Apps/LlrfControl/demo`) read PARAS from the same
  `configure/RELEASE.pri`.
* `Tests/LlrfControlGui`: the LlrfControl GUI test as a qmake project
  (`CONFIG+=tests`), built into `Tests/bin`. The stub checks take PARAS from
  `configure/RELEASE.pri` and use its installed headers.
* Known: LEHIPA does not build (needs `TableWidget::pageCount()` and
  `pageChanged()` in ParasQt/Linac) and is left out of `paras-apps.pro`.
