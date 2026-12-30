<p align="center"><img src="../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS FreeRTOS platform — ZynqMP A53, no Vitis

Part of paras-thirdparty (`zynqmp/`; in PARAS until 4.22.0 as
`tools/freertos-zynqmp`). Normally built by an App TOP
(`make OS=FREERTOS BOARD=<board>`), or here with
`make platform BOARD=qemu-zcu102|bz10v2|zcu216`. Full guide: PARAS
`docs/FREERTOS_ZYNQMP_GUIDE.md`.

Builds FreeRTOS, FreeRTOS+TCP and PARAS from source into one aarch64 ELF and
runs it in QEMU (`xlnx-zcu102`), the same way as the RTEMS 7 build.

## What you need

| Tool | Where |
|---|---|
| `aarch64-none-elf-gcc` | Arm GNU Toolchain (developer.arm.com) or xPack `aarch64-none-elf-gcc` |
| `qemu-system-aarch64` | distro package (`qemu-system-arm` on Debian/Ubuntu) |
| `cmake` ≥ 3.20, `git` | distro packages |

## Quick start

```bash
../scripts/fetch.sh                        # embeddedsw + FreeRTOS+TCP + Mbed TLS into ../src (pinned)
scripts/build.sh                           # -> build-qemu/smoke_test.elf
scripts/run-qemu.sh build-qemu/smoke_test.elf
```

Expected console:

```
=== PARAS smoke test: FreeRTOS V10.6.1 + FreeRTOS+TCP on ZynqMP A53 ===
PARAS: network up, IP 10.0.3.15
SMOKE: TCP echo listening on port 7
tick 5000 (expect +5000 every 5 s), free heap ...
```

From the host: `nc localhost 7007` echoes what you type.
For PARAS use `EPICS=1 scripts/run-qemu.sh ...` to also forward the PVA/CA ports
(host ports are configurable if a local IOC already uses 5064-5076).
Check the `tick` lines against a wall clock — if they come faster or slower,
fix `PARAS_CNTFRQ_HZ` (see below).

Then an IOC from its App TOP (RELEASE.site or configure/RELEASE names PARAS and this folder):

```bash
cd iocs/paras-testioc-1.1.0
make OS=FREERTOS BOARD=QEMU                # base for the target + bin/FREERTOS_ZYNQMP/testioc
EPICS=1 HOST_PVA_UDP=15076 make run-qemu OS=FREERTOS BOARD=QEMU IOC=testioc
```

The build directory exports `paras-platform.mk` (compiler, flags, include
paths, libraries, linker script, `ZYNQMP_THIRDPARTY`, `ZYNQMP_MBEDTLS_DIR`)
for PARAS base. `main()` is PARAS's `OSAL/FreeRTOS/zynqmp/paras_start.cpp`
(`libparas-start.a` for Apps): it brings the network up and calls the App's
main (compiled as `paras_app_main`) with `/paras/st.cmd`, which
`port/paras_romfs.c` serves from the archive linked into the image.

## Layout

| Path | Contents |
|---|---|
| `../src/embeddedsw` | Xilinx standalone BSP (boot, MMU, caches), GIC/GEM/UART drivers, Xilinx FreeRTOS kernel + Cortex-A53 port, A53 linker template |
| `../src/FreeRTOS-Plus-TCP` | TCP/IP stack + `xilinx_ultrascale` GEM driver |
| `bsp/bz10v2/`, `bsp/zcu216/` | Same for the BZ10V2 and the ZCU216 (TIFR Linac RFSoC) boards; boot files in `vendor/<board>/` |
| `bsp/qemu-zcu102/` | Hand-written `xparameters.h`, `bspconfig.h`, `FreeRTOSConfig.h`, `FreeRTOSIPConfig.h` (what Vitis would generate from the XSA) |
| `port/` | Glue: generic-timer tick + IRQ dispatch, `usleep`/`XTime`, newlib malloc lock, heap statistics, UART console, ROM file system, GEM IRQ handler, FreeRTOS+TCP bring-up + PARAS network API |
| `app/` | `smoke_main.c` (no PARAS); PARAS `main()` is in PARAS (`OSAL/FreeRTOS/zynqmp`) |

## Decisions worth knowing

* **EL3.** The Xilinx FreeRTOS Cortex-A53 port runs at EL3, so QEMU is started
  with `secure=on`.
* **Tick = ARM generic timer** (secure physical timer, PPI 29) instead of a TTC.
  It is part of the core, so QEMU emulates it exactly and the board needs no
  timer allocation.
* **`PARAS_CNTFRQ_HZ`.** boot.S writes this into `CNTFRQ_EL0`. QEMU's A53 counter
  runs at 62.5 MHz (default here). On the board use the real system-counter
  frequency (normally 100 MHz): `-DPARAS_CNTFRQ_HZ=100000000`.
* **One heap (heap_3).** `pvPortMalloc()` is `malloc()`, as in the PARAS POSIX
  build: FreeRTOS, FreeRTOS+TCP and C++ `new` share newlib's heap
  (`PARAS_HEAP_SIZE`, 512 MB), made task-safe in `port/newlib_lock_freertos.c`.
* **Network address** is a platform setting: `-DPARAS_NET_IP=10,0,0,5`
  `-DPARAS_NET_GW=...` `-DPARAS_NET_MAC=...` on `scripts/build.sh`.
* **No CRL_APB writes in QEMU.** `XPAR_PSU_ETHERNET_n_ENET_SLCR_*` are left
  undefined for QEMU so the GEM driver skips the clock-divider registers QEMU
  does not model. Define them for the board.
* **GEM0 in QEMU, board GEM on the board.** QEMU's network back-end is put on
  GEM0; the placeholder-NIC trick for GEM3 did not work with QEMU 9.x. The
  index only selects a base address/IRQ, so this does not affect the board.
* **GEM interrupt handler.** paras-thirdparty's `zynqmp/port/xemacps_intr_paras.c` replaces the vendor
  `XEmacPs_IntrHandler`, which reads the interrupt status twice; QEMU clears
  it on read, so RX/TX-complete events were lost.
* **`QEMU` define.** Set by `-DPARAS_QEMU=ON`: enables the UART in
  `paras_console.c` and skips one GIC running-priority assert that QEMU's GIC
  model cannot satisfy (Xilinx's own port provides this switch).
* **Kernel version.** The Xilinx kernel is V10.6.1 (matched to its A53 port).
  If your POSIX build uses V11, check `FreeRTOSConfig.h` settings carry over.

## BZ10V2 board

`bsp/bz10v2/` holds the board description, taken from the vendor's Vitis
platform (`test3.xsa`, SDT `pcw.dtsi`, generated `xparameters.h`):

| Item | Value |
|---|---|
| Ethernet | GEM3 `0xFF0E0000`, IRQ 95, RGMII-ID, ref clock 124.998749 MHz, divisors 12/1, 60/1, 60/10 |
| PHY | JLSemi JL2121 or Micrel KSZ9031 on MDIO, address auto-detected |
| Console | UART0 `0xFF000000`, 115200 (set up by the FSBL) |
| System counter | 33.333 MHz (`IOU_SCNTRS` base frequency programmed by `psu_init`) |
| DDR | `0x0`-`0x7FEFFFFF` (+ `0x8_0000_0000` 2 GB) |
| Network default | 192.168.1.10/24, gw 192.168.1.1 (same as the vendor echo server) |

The vendor lwIP driver was modified for the board's PHYs. FreeRTOS+TCP already
handles the KSZ9031; paras-thirdparty's `zynqmp/patches/freertos-plus-tcp-jl2121-phy.patch` adds the
JL2121 (same sequence as the vendor code) and a plain IEEE fallback for any
other PHY. `../scripts/fetch.sh` (`make fetch`) applies it.

The boot files from the vendor platform (FSBL sources and BSP, bitstream) are in
`vendor/bz10v2/` (see its README). An App TOP does all of this with
`make OS=FREERTOS BOARD=BZ10V2`; by hand:

```bash
BOARD=bz10v2 scripts/build.sh                 # -> build-bz10v2/
#   NET_IP=10,1,2,3 NET_GW=10,1,2,1 BOARD=bz10v2 scripts/build.sh   other address

scripts/build-fsbl.sh                         # -> build-bz10v2/boot/fsbl.elf
scripts/make-bootbin.sh                       # smoke test -> build-bz10v2/boot/BOOT.BIN
scripts/make-bootbin.sh APP=../../build/FREERTOS_ZYNQMP_BZ10V2/PVAServerDemo
```

Copy `BOOT.BIN` to the SD card (FAT32, first partition) and boot in SD mode.
No PMU firmware is included (as in the vendor's Vitis image); the FSBL's
"PMU-FW is not running" line is expected. The smoke test prints a heartbeat on UART0 and answers TCP echo on port 7
(`nc 192.168.1.10 7`). The FSBL starts the application on A53-0 at EL3
(`exception_level=el-3`, no ATF), as on QEMU.

The FSBL is built without LTO (the vendor BSP libraries carry LTO data of an
older GCC), which makes it a few KB too large for OCM; the NAND, QSPI, USB and
TPM boot code is therefore left out. SD boot is unaffected. `FSBL_OPTS=""`
builds the full FSBL (needs LTO, not supported yet).

Any part can be given explicitly (`FSBL=`, `PMUFW=`, `BIT=` or `BIT=none`,
`APP=`, `OUT=`), e.g. an `fsbl.elf` from the vendor tools. Use your own MAC per board: `-DPARAS_NET_MAC=...`.
