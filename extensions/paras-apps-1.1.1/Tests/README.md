<p align="center"><img src="../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# paras-apps tests

PARAS is taken from `configure/RELEASE.pri` (or given as the first argument).

| Test | Needs | Run |
|---|---|---|
| Compile checks against `qtstub/` (Qt's signatures, nothing implemented) | g++, PARAS headers; no Qt | `Tests/check_llrfcontrol.sh`, `check_llrfpanel.sh`, `check_runmanager.sh` |
| LlrfControl PVs: every PV of the configuration exists with the right type, and the simulation answers (lock, rotators) | `sims/iocBoot/iocllrfsim` running | `PARAS=... python3 Tests/check_llrfcontrol_pvs.py --sim` |
| RunManager PVs through a real run | PARAS, paras-sequencer 0.3.0+ | `python3 Tests/check_runmanager_pvs.py $PARAS $PSEQ` |
| LlrfControl GUI: drives the real window (table, menus, sliders, graphs, configure dialog) | Qt, an X display, the soft IOC | see below |

GUI test:

```bash
cd build && qmake ../paras-apps.pro CONFIG+=tests && make -j"$(nproc)"
make -C ../sims && cd ../sims/iocBoot/iocllrfsim && ../../bin/LINUX/llrfsim st.cmd &   # the soft IOC
EPICS_PVA_ADDR_LIST=127.0.0.1 EPICS_PVA_AUTO_ADDR_LIST=NO \
    ../../../../../Tests/bin/llrfcontrol_guitest "" /tmp       # config: Apps/LlrfControl/config
```

It prints PASS/FAIL per check, ends with `ALL PASS`, and saves three
screenshots (`gui_*.png`) in the folder given second.

The simulators themselves are in `../sims` (one TOP, one IOC per GUI).
