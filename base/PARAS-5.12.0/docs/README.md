<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS documentation

## Guides

| Document | Covers |
|---|---|
| [../README.md](../README.md) | Overview and quick start: IOC, archiver, simulation |
| [CLIENT.md](CLIENT.md) | The client library (CA and pvAccess), diagnostics |
| [CA_SERVER.md](CA_SERVER.md) | The Channel Access server |
| [ACCESS_SECURITY.md](ACCESS_SECURITY.md) | Access security: who may read and write which records (`.acf`) |
| [COMMENTING.md](COMMENTING.md) | Commenting rules (Doxygen style) and the API documentation pages (`make docs-api`) |
| [SPVA.md](SPVA.md) | Secure PVA (TLS 1.3, X.509): build, keychain, configuration, design |
| [APPS.md](APPS.md) | Core libraries (lib/<OS>, shared/static), TOPs and xxxApps, st.cmd, makeApp, make dist |
| [RELEASING.md](RELEASING.md) | Versions, release checks, archives |
| [SOURCE_CODE_GUIDE.md](SOURCE_CODE_GUIDE.md) | Source layout and main classes |
| [BUILD_CONFIGURATION.md](BUILD_CONFIGURATION.md) | Component selection, `menuconfig`, generated `paras_config.h` and DBD |
| [EPICS_SEMANTICS.md](EPICS_SEMANTICS.md) | SCAN, FLNK, I/O Intr, events and other IOC behaviour |
| [TIMESTAMP.md](TIMESTAMP.md) | Clock sources, record timestamps, TSE, PINI, UDF, structure records |
| [PVA_CLIENT_TOOLS.md](PVA_CLIENT_TOOLS.md) | Which EPICS client tools work with PARAS |
| [DEVICE_SUPPORT_SEPARATION.md](DEVICE_SUPPORT_SEPARATION.md) | Record support vs device support |
| [WAVEFORM_NESTED_SUPPORT.md](WAVEFORM_NESTED_SUPPORT.md) | Waveforms and nested structures |
| [NTNDARRAY.md](NTNDARRAY.md) | NTNDArray records |
| [COVERAGE.md](COVERAGE.md) | Coverage report, CI gate, remaining gaps |

Per-folder READMEs stay next to their code: `OSAL/README.md` (with
`OSAL/FreeRTOS/README_FreeRTOS.md`, `OSAL/uCOS3/README_UCOS3.md`,
`OSAL/README_TimerEvent.md`), `Shell/README.md`, `Scanner/README.md` and
`Demo/PVAServerDemo/README.md`. The simulation twin and its beamlines are
documented in the paras-sim package (since 5.10.0).

## Reports (`reports/`)

Review, fix and validation records, by version.

| Report | |
|---|---|
| [PARAS_V10_REVIEW_FIXES.md](reports/PARAS_V10_REVIEW_FIXES.md) | V10 review fixes |
| [V14_MONITOR_FIX.md](reports/V14_MONITOR_FIX.md) | V14 monitor-update fix |
| [V15_3_15_4_IOCSHELL.md](reports/V15_3_15_4_IOCSHELL.md) | V15.3/V15.4 IOC shell |
| [V17_DBD_DATABASE.md](reports/V17_DBD_DATABASE.md) | V17 DBD-driven device support |
| [PARAS_V17_REVIEW_FIXES.md](reports/PARAS_V17_REVIEW_FIXES.md) | V17 review fixes |
| [V17_VALIDATION.md](reports/V17_VALIDATION.md) | V17 validation record |
| [FREERTOS_TARGET_VALIDATION.md](reports/FREERTOS_TARGET_VALIDATION.md) | FreeRTOS monitor-delivery validation |
| [VALUE_ALARM_FIX.md](reports/VALUE_ALARM_FIX.md) | Value-alarm evaluation fix |
| [ALARM_TIMESTAMP_FINAL_VALIDATION.md](reports/ALARM_TIMESTAMP_FINAL_VALIDATION.md) | Alarm and timestamp validation |

`build.log` is an old Linux build log (banner only, from before the Makefile
default-goal fix).

Generated reports are not kept here: `make OS=LINUX coverage` writes the
coverage report to `coverage/` (uploaded by CI as `paras-linux-coverage`).

## Patches (`patches/`)

Historical change sets, applied in order:
`PARAS_step1_device_support.patch`, `PARAS_step2_database_locking.patch`,
`PARAS_step3_monitor_concurrency.patch`.

## Reference

The EPICS database definition reference (`6. Database Definition.pdf`, from
the EPICS Application Developer's Guide) is third-party documentation and is
kept in paras-thirdparty, `docs/reference/` ([THIRD_PARTY.md](THIRD_PARTY.md)).
