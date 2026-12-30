# psu-support-app: an external PARAS-FRAMEWORK project

A complete IOC project that lives **outside** the PARAS sources, in its own
repository, like an EPICS application with its support module. It builds
against an installed PARAS-FRAMEWORK with pkg-config and nothing else.

```
psu-support-app/
  Makefile               builds the module and the IOC; make test
  psuSupport/            the support module (device support for a TCP power supply)
    src/PsuDevice.h/.cpp   driver: connection + poll task per supply (PARAS OSAL only)
    src/devPsu.cpp         device support DTYP "PSU" for ai/bi/stringin/ao/bo, PARAS_MODULE,
                           shell command psuReport
    db/psu.db              database template (macros P, PORT, IMAX)
  psuIoc/src/main.cpp    the IOC: --port options + paras::iocMain + the module
  iocBoot/st.sh          start script for two supplies
  sim/psu_sim.py         simulator of the supply (one TCP port per supply)
  test/run_test.sh       end-to-end test (simulator + IOC + PARAS client tools)
```

## Build, run, test

```sh
export PKG_CONFIG_PATH=<framework prefix>/lib/pkgconfig
export PATH=<framework prefix>/bin:$PATH
make                                   # psuSupport/libpsuSupport.a, psuIoc/psuIoc
make test                              # PASS: psu-support-app

python3 sim/psu_sim.py 9101 9102 &     # two simulated supplies
iocBoot/st.sh                          # IOC shell: psuReport, dbl, dbpr LINAC:PS1:CURR:RB
```

In another terminal:

```sh
paras-caput LINAC:PS1:CURR:SP 10
paras-caput LINAC:PS1:OUT:SP 1
paras-camonitor LINAC:PS1:CURR:RB LINAC:PS1:POWER     # ramps to 10 A, 25 W
```

For real supplies, change the `--port NAME=host:port[,pollMs]` lines in
`iocBoot/st.sh`. The protocol is described in `psuSupport/src/PsuDevice.h`;
adapt `PsuDevice.cpp` to another instrument.

## What it shows

| Framework feature | Where |
|---|---|
| Support module built out of the tree | `PARAS_MODULE(psuSupport, "1.0.0")` in `devPsu.cpp`; one `ioc.addModule()` in `main.cpp` |
| Device support with private data, INP/OUT parsing | `DevPsuIn`, `DevPsuOut` |
| `SCAN "I/O Intr"` | the poll task calls `paras::scanIoRequest()` when a readback changes; `getIoIntInfo()` |
| Device alarms | lost supply: INVALID/COMM; `ERR ...` reply: MAJOR/WRITE (`deviceAlarm()`); cleared on reconnect |
| Driver start-up after record init | `DeviceSupport::init(1)` starts the poll tasks |
| Portable driver | sockets, tasks and mutexes from the PARAS OSAL: runs on the RTOS ports too |
| Shell command from a module | `psuReport` |
| Database template with macros and defaults | `psu.db`: `$(P)`, `$(PORT)`, `$(IMAX=100)` |
| Built-in records on module records | `$(P)POWER` (calc, CP links) |
| Standard command line in your own IOC | `paras::iocMain(argc, argv, setup)` plus own `--port` option |

Slow, message-based instruments can also use asynchronous processing
(`kDevicePending`, `setCompletion()`, see `DeviceSupport.h`): the built-in
StreamDevice support (`DeviceSupport/DevStream.cpp`) is the reference.
