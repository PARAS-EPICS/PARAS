# ScopePanel

The panel of the scope IOC: asyn's testAsynPortDriver ported to PARAS
(`docs/examples/paras-asyn-port-demo`, Developers Guide Module 6 episodes 2-3).
One window:

- left: the scope screen (10 x 10 divisions, `$(P)$(R)Waveform_RBV`, no
  autoscale); under it, the IOC's reason when a write fails.
- right: Run / Stop and Run_RBV; Time/div and Volts/div as combo boxes
  filled from the mbbo state names (ZRST...), written by state number;
  Offset, Trigger delay, Noise, Update time (Enter writes); Min, Max, Mean,
  Update time read-backs with units and alarm colours.

    ScopePanel [prefix]          # default testAPD:scope1:

It finds the IOC with the EPICS_PVA_* variables, like any PVA client.

Checks without Qt: `Tests/check_scopepanel.sh PARAS` compiles it against the
Qt stub; `Tests/check_scopepanel_pvs.py [prefix]`, with the scope IOC
running, checks the PVs the panel uses and drives a menu the way it does.
