# Changelog: paras-thirdparty

## [1.0.3] - 2026-12-25 (PARAS 5.8.0)

- `BOARD=` in any case, the same words as PARAS 5.8.0 and the TOPs
  (`make OS=FREERTOS BOARD=BZ10V2`): `make platform BOARD=BZ10V2`,
  `BOARD=ZCU216`, `BOARD=QEMU` (= qemu-zcu102). Folders unchanged
  (`zynqmp/build-bz10v2`, `build-qemu`, ...).

## [1.0.2] - 2026-12-15

### Fixed
- `run-qemu` (zynqmp/scripts/run-qemu.sh, also used by zephyr/): QEMU aborted
  at start on multi-core hosts with newer QEMU: `tcg_register_thread:
  assertion failed: (n < tcg_max_ctxs)`. xlnx-zcu102 creates all its cores
  even with `-smp 1`, more than multi-threaded TCG reserved. QEMU now runs
  with `-accel tcg,thread=single` (`QEMU_ACCEL` to change; with one core in
  use it costs nothing).

### Added
- `QEMU_EXTRA="..."`: more QEMU options for `run-qemu`.

## [1.0.1] - 2026-12-14

### Added
- `make bootbin ... BIT=<.bit|none> FSBL=<elf> PMUFW=<elf|none>`: another
  Vivado design than the board's in `zynqmp/vendor/<board>` (the App TOP's
  `ZYNQMP_BIT`, `ZYNQMP_FSBL`, `ZYNQMP_PMUFW`, PARAS 5.0.3).

## [1.0.0] - 2026-12-14 (PARAS 5.0.0)

- First release. Moved out of the PARAS tree (until PARAS 4.22.0):
  the board vendor boot files (`tools/freertos-zynqmp/vendor` -> `zynqmp/vendor`),
  the FreeRTOS+TCP patch (`tools/freertos-zynqmp/patches` -> `zynqmp/patches`),
  the GEM handler derived from embeddedsw
  (`tools/freertos-zynqmp/port/xemacps_intr_paras.c` -> `zynqmp/port`),
  `THIRD_PARTY_NOTICES.md`, `licenses/` and the EPICS reference
  `docs/reference/6. Database Definition.pdf`.
- Downloads go to `src/` here (`make fetch`, was
  `tools/freertos-zynqmp/third_party` and `third_party/mbedtls` in PARAS);
  `make bootgen` builds bootgen here.
- The FreeRTOS ZynqMP platform build moved here from PARAS
  (`tools/freertos-zynqmp` -> `zynqmp/`: CMake, `bsp/`, `port/`, `app/`,
  `scripts/`), and the Zephyr BZ10V2 boards (`tools/zephyr-zynqmp` -> `zephyr/`).
  `make platform BOARD=...` builds `zynqmp/build-qemu` or `zynqmp/build-<board>`;
  its `paras-platform.mk` now names `ZYNQMP_THIRDPARTY` and `ZYNQMP_MBEDTLS_DIR`.
  `paras_start.cpp` and the entropy and fault code stay in PARAS
  (`OSAL/FreeRTOS/zynqmp`).
- `make bootbin BOARD= APP= OUT=` and `make run-qemu APP=`: used by App TOPs
  (`make TARGET=FREERTOS_ZYNQMP_<BOARD>`) and by PARAS's `zynqmp-bootbin`.
- `make notices OUT=<dir>`: the notices put next to `BOOT.BIN`, with newlib's
  licence files from the toolchain.
