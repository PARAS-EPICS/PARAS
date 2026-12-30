<p align="center"><img src="../../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# LlrfPanel

An operator panel for one LLRF cavity of the tutorial's `llrf` IOC (records
`LLRF:CAV1:*`, `llrfApp` of the PARAS App development tutorial): status,
Run/Stop, amplitude and phase read-backs with their alarm colours, the two
setpoints, and the amplitude waveform of the last pulse.

| Part | ParasQt piece |
|---|---|
| read-backs | `ParasPVLabel` (value, units, alarm colour) |
| setpoints | `ParasPVLineEdit` (write on Enter) |
| Run / Stop | `ParasPVManager::writePV` |
| waveform | `registerPV` + the `pvValueChanged` signal, drawn by `WaveformView` |
| refused writes | the `pvWriteCompleted` signal carries the IOC's reason |

## Build and run

```
mkdir -p build && cd build                       # in the paras-apps package
qmake ../paras-apps.pro && make -j"$(nproc)"      # PARAS: configure/RELEASE.pri
EPICS_PVA_ADDR_LIST=127.0.0.1 EPICS_PVA_AUTO_ADDR_LIST=NO ../bin/LlrfPanel LLRF:CAV1:
```

`Tests/check_llrfpanel.sh` compiles it against a Qt stand-in on a host
without Qt (a syntax check, not a build).
