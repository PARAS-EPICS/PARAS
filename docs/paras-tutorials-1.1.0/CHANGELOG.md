# Changelog: paras-tutorials

## [1.1.0] - 2026-12-25 (PARAS 5.8.0, paras-thirdparty 1.0.3)

- Board builds use the one convention of PARAS 5.8.0 and paras-thirdparty
  1.0.3: `make OS=FREERTOS BOARD=BZ10V2` (or `BOARD=ZCU216`, `BOARD=QEMU`, any
  case) instead of `make TARGET=FREERTOS_ZYNQMP_BZ10V2`, which still works.
  Output folders are unchanged (`bin/FREERTOS_ZYNQMP_BZ10V2/...`).
- `configure/CONFIG`, `RULES_APP`, `RULES_TOP` from PARAS 5.8.0
  (`makeApp.py --update-rules`): also support modules, `INC` headers, the
  two-pass library build, and a TOP library named `paras-*` links from the TOP.

## [1.0.1] - 2026-12-16 (PARAS 5.0.4, paras-thirdparty 1.0.2)

- configure/ from PARAS 5.0.4: build from an installed PARAS (libraries only,
  as EPICS base's INSTALL_LOCATION). `PARAS_BASE_BUILD` now defaults to YES for
  a PARAS source tree and NO for an installed PARAS (`make install-base`).

## [1.0.0] - 2026-12-14 (PARAS core 5.0.0)

- First release as its own TOP. The kernel-module tutorials were
  `Demo/IrqTutorial` and `Demo/DmaTutorial` in the PARAS core until 4.22.0;
  they are now `IrqTutorialApp` and `DmaTutorialApp`, so that the core holds
  no GPL code.
- The `irqin` record type is added by the App's support module
  (`module.recordType`, core 5.0.0) instead of `PARAS_RECORD_IRQIN=y`; the
  device supports by the modules instead of `PARAS_DEVICE_IRQIN_KERNEL` and
  `PARAS_DEVICE_NDARRAY_DMA_KERNEL`.
- Databases take `INP` as a macro (default the device file), so st.cmd can
  point them at the FIFO stand-in or the simulated ring.
- `make test`: both tutorials end to end without kernel modules.
- configure/ from core 5.0.0 (the build runs from this TOP): configure/RELEASE
  names PARAS-5.0.0 and paras-thirdparty-1.0.0; `make` builds PARAS base for
  the target first (`PARAS_BASE_CONFIG ?= config/ca_pva.config`,
  `PARAS_BASE_OPTIONS ?= PARAS_PROTO_SPVA=y` in configure/CONFIG_SITE;
  `PARAS_BASE_BUILD=NO` to use base as it is); `TARGET=` (was `OS=`, still
  accepted). `make dist` puts the core's licence into `notices/paras/` and
  paras-thirdparty's notices into `notices/thirdparty/`.
