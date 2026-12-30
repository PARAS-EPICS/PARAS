<p align="center"><img src="docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# paras-thirdparty

The third-party code that PARAS builds use, kept out of the PARAS tree so that
PARAS holds only PARAS-licensed files. What is here, its licences and what a
release needs: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Where it goes

In a PARAS site: `thirdparty/paras-thirdparty-<version>/`; `./setup.sh` names
it in `RELEASE.site`, which every TOP of the site reads. Elsewhere an App TOP
names it in `configure/RELEASE.local`, next to PARAS base:

    PARAS            = /path/to/base/current
    PARAS_THIRDPARTY = /path/to/paras-thirdparty-1.0.3

PARAS base does not look for it. `make OS=FREERTOS BOARD=<board>` in the TOP
(BZ10V2, ZCU216, QEMU) builds the platform here when it is missing and gives
base its path.

## Its own build

    make fetch                         # embeddedsw, FreeRTOS+TCP, Mbed TLS -> src/, patches applied
    make platform BOARD=qemu-zcu102    # FreeRTOS ZynqMP platform -> zynqmp/build-qemu (bz10v2, zcu216: build-<board>)
    make bootgen                       # src/bootgen for BOOT.BIN (needs g++ and libssl-dev)
    make bootbin BOARD=b APP=elf OUT=f # FSBL + bitstream + program -> BOOT.BIN
    make run-qemu APP=elf              # a FreeRTOS ZynqMP image in QEMU (xlnx-zcu102)
    make status                        # what is downloaded and built
    make notices OUT=d                 # the notices to give with a PARAS image
    make check                         # licence lines and notices complete (PARAS=<PARAS tree>)

| PARAS step | Uses |
|---|---|
| App TOP `make OS=FREERTOS BOARD=<board>` | `make platform` (once), `zynqmp/build-*/paras-platform.mk`, then `make bootbin`, `make notices` for a board |
| PARAS base `OS=FREERTOS FREERTOS_PORT=ZYNQMP ZYNQMP_PLATFORM=zynqmp/build-*` | the platform, `src/mbedtls` (`ZYNQMP_MBEDTLS_DIR`) |
| Secure PVA with Mbed TLS on Linux | `src/mbedtls` (the TOP passes `MBEDTLS_DIR`) |
| Zephyr BZ10V2 (`west build -b bz10v2 ...`) | `zephyr/` boards and scripts |

## Layout

| Folder | |
|---|---|
| `zynqmp/CMakeLists.txt`, `cmake/`, `bsp/` | the FreeRTOS ZynqMP platform build and the board descriptions (QEMU, BZ10V2, ZCU216) |
| `zynqmp/port/` | platform glue (network, console, ROM file system, tick, newlib locks; PARAS licence) and `xemacps_intr_paras.c` (MIT, from embeddedsw) |
| `zynqmp/scripts/` | `build.sh`, `build-fsbl.sh`, `make-bootbin.sh`, `run-qemu.sh` |
| `zynqmp/app/` | `smoke_main.c`: FreeRTOS + TCP echo check without PARAS |
| `zynqmp/vendor/bz10v2`, `zynqmp/vendor/zcu216` | board vendor boot files (README in each) |
| `zynqmp/patches/` | FreeRTOS+TCP patches |
| `zephyr/` | Zephyr boards `bz10v2`, `bz10v2_qemu` and their QEMU/BOOT.BIN scripts |
| `licenses/` | licence texts |
| `src/` | downloads (not in the package) |
