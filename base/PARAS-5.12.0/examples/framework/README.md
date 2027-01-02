# PARAS-FRAMEWORK examples

Built OUTSIDE the PARAS tree, against an installed framework, with pkg-config only:

```sh
export PKG_CONFIG_PATH=<prefix>/lib/pkgconfig
cp -r <prefix>/share/paras/examples ~/paras-examples && cd ~/paras-examples
make -C sinegen-module          # support module  -> libsinegen.a
make -C linac-ioc               # IOC application -> linac-ioc
cd linac-ioc && ./linac-ioc     # shell: try `linacInfo`, `dbl`; Ctrl+C or `exit` to stop
```

In another terminal:

```sh
paras-pvmonitor LINAC:CAV1:SIG
paras-caput LINAC:CAV1:AMP 2        # the module's ao changes the generator
paras-caget LINAC:CAV2:AMP          # 4: from the macros of the second database load
```

| | |
|---|---|
| `sinegen-module/` | device support `"Sine Generator"` for ai (signal) and ao (amp/period/offset), registered with `PARAS_MODULE` |
| `linac-ioc/` | application with `paras::Ioc`: adds the module, loads `linac.db` twice with macros, adds the shell command `linacInfo` |
| `psu-support-app/` | **a complete external project** (module + IOC + simulator + test) for a TCP power supply: I/O Intr, device alarms, OSAL driver, module shell command; see its README |

See docs/FRAMEWORK.md in the PARAS sources.
