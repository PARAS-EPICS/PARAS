# Changelog: paras-testioc

## [1.1.0] - 2026-12-25 (PARAS 5.8.0, paras-thirdparty 1.0.3)

- Board builds use the one convention of PARAS 5.8.0 and paras-thirdparty
  1.0.3: `make OS=FREERTOS BOARD=BZ10V2` (or `BOARD=ZCU216`, `BOARD=QEMU`, any
  case) instead of `make TARGET=FREERTOS_ZYNQMP_BZ10V2`, which still works.
  Output folders are unchanged (`bin/FREERTOS_ZYNQMP_BZ10V2/...`).
- `configure/CONFIG`, `RULES_APP`, `RULES_TOP` from PARAS 5.8.0
  (`makeApp.py --update-rules`): also support modules, `INC` headers, the
  two-pass library build, and a TOP library named `paras-*` links from the TOP.
- README: QEMU, board and entropy commands in the new form.

## [1.0.2] - 2026-12-16 (PARAS 5.0.4, paras-thirdparty 1.0.2)

- configure/ from PARAS 5.0.4: build from an installed PARAS (libraries only,
  as EPICS base's INSTALL_LOCATION). `PARAS_BASE_BUILD` now defaults to YES for
  a PARAS source tree and NO for an installed PARAS (`make install-base`).

## [1.0.1] - 2026-12-14 (PARAS 5.0.3, paras-thirdparty 1.0.1)

- AXI DMA loopback example (BZ10V2 design_2): `axidma.db`, board files
  `iocBoot/ioctestioc/axidma.hal` and `axidma-sim.hal`, lines in `st.cmd`
  (commented out) with `halLoadBoard("$(IOCBOOT)/...")`.
- configure/ from PARAS 5.0.3: `IOCBOOT` in envPaths, `*.hal` in the image,
  `ZYNQMP_BIT` / `ZYNQMP_FSBL` / `ZYNQMP_PMUFW` for the design in BOOT.BIN.

## [1.0.0] - 2026-12-14 (PARAS 5.0.0)

- First release: test IOC TOP (`TEST:HEARTBEAT`, `AO`/`AI`, `LONGOUT`/`LONGIN`)
  for host, QEMU (`TARGET=FREERTOS_ZYNQMP`) and boards
  (`TARGET=FREERTOS_ZYNQMP_BZ10V2`, `_ZCU216`) built from the App folder.
  Replaces the run-book flows that used PARAS's `zynqmp-bootbin` with a db.
