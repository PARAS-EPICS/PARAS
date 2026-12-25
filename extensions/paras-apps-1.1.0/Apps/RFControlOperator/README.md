# PARAS RFControl Operator — ParasQt 1.2.0

This is the PVA operator application added to the supplied ParasQt 1.2.0 tree. It follows the Linac RFControl interaction pattern: reusable numeric/slider controls, phase setpoint with continuous jog and an explicit STOP, digital command controls, live process readbacks, status indications and waveform plots. It is built on `ParasPVManager` and the native PARAS client; the widgets do not create independent PVA clients.

## Included operator pages

- **Overview** — amplitude, phase, forward/reflected/pickup power, detuning, field lock and interlock, plus RF drive / feedback commands and a confirmed reset action.
- **RF Control** — setpoint entry for amplitude, phase, phase rotation, detuning and waveform divider.
- **Analog Control** — reusable `ParasAnalogControlWidget` instances and the `ParasPhaseControlWidget`.
- **Digital Control** — reusable `ParasDigitalControlWidget` instances for RF drive and feedback loop.
- **Waveforms** — pickup, forward, reflected and reference waveform traces.
- **Diagnostics** — heartbeat, sequence, IRQ count, overruns, model version, frame count, waveform divider and latency placeholder PVs.

## PV mapping

The supplied demo database is `sims/softApp/Db/llrf_controller_soft.db`, with prefix `LLRF:CAV01:`. The application currently targets this single cavity. It deliberately does not pretend that the demo database defines a multi-cavity selector or independent RF_ON / ENABLE readback channels.

The RF_ON and ENABLE digital widgets display the same command record's monitored value because the supplied database has no separate readback PV for either command. The Overview page separately shows `STAT:LOCKED` and `STAT:INTERLOCK`. For a production IOC, map the widgets to independent status/readback PVs and approved machine limits/interlocks.

`LAT:IRQ_TASK`, `LAT:IRQ_TASK_MAX`, `LAT:SCAN`, `LAT:SCAN_MAX`, `LAT:WAVE`, `LAT:WAVE_MAX`, `LAT:HIST` and `DIAG:MISSED_IRQ` are explicitly marked as placeholders in the supplied Soft IOC database; zero values are not timing measurements.

## Build

RFControlOperator is built with the rest of the paras-apps package:

```bash
mkdir -p build && cd build                       # in the paras-apps package
qmake ../paras-apps.pro && make -j"$(nproc)"      # PARAS: configure/RELEASE.pri
```

It links `lib/libParasQtCore.a` (which holds the analog, digital and phase
control widgets) and the PARAS client library from `$PARAS/lib/LINUX`.

## Run with the supplied Soft IOC

Start the soft IOC from the package's `sims/`, then the application in another terminal:

```bash
make -C sims && cd sims/iocBoot/iocrfcontrol && ../../bin/LINUX/simioc st.cmd
```

```bash
export PARAS_CLIENT_PROVIDER=pva
export EPICS_PVA_AUTO_ADDR_LIST=YES
bin/RFControlOperator
```

If the IOC is on another host, configure `EPICS_PVA_ADDR_LIST` for that host according to the PARAS client configuration. Do not use the soft database's scaling or placeholder behavior as a hardware configuration.

## Operator behavior / safety

- Numeric and slider setpoints are separate from measured readbacks.
- Phase jog uses base, 10× and 100× step rates. Press-and-hold repeats at 150 ms; releasing either direction or pressing **STOP** stops the repeat timer. Disconnecting the command PV also stops the timer.
- The phase widget clamps command targets to -180…+180 degrees, matching the supplied demo DB. Production limits must come from the IOC/device support, not this demo default.
- Reset requires an operator confirmation and is pulsed back to idle by the application. Production reset/interlock behavior must be validated against the real controller.
- This package is source integration only. It has not been compiled or exercised against a live IOC in this environment because Qt development tools/qmake are not installed here.
