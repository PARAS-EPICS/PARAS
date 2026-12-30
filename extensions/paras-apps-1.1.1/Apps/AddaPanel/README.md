# AddaPanel

The operator panel of the adda IOC's control loop (`iocs/adda`, a 1 kHz PI
loop in the driver task `adda-ctl`). One window:

- left: the last second of the loop (`$(P)TRACE`, 1000 points, one per
  cycle) with the setpoint as a dashed line; under it, the IOC's reason when
  a write is refused (the WRITE alarm message, e.g. "KP must be 0..1000").
- right: Loop On / Loop Off and the loop state; Setpoint, KP, KI (Enter
  writes); PV, OUT, Error, DAC now, Period, Jitter, Cycles, Overruns with
  units and alarm colours; Reset timing.

    AddaPanel [prefix]          # default adda:

It finds the IOC with the EPICS_PVA_* variables, like any PVA client.

Checks without Qt: `Tests/check_addapanel.sh PARAS` compiles it against the
Qt stub; `Tests/check_addapanel_pvs.py [prefix]`, with the adda IOC running
and the loop off, drives the PVs the way the panel does.
