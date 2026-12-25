# ZCU216 boot files (TIFR Linac RFSoC design)

Files taken from the Vitis platform `baremetal_09_01_freertos` (classic
Vitis/XSCT, FreeRTOS domain on `psu_cortexa53_0`, hardware
`design_1_wrapper.xsa`), so the SD-card image can be made without Vitis.
Only what the boot needs is kept.

| File | From (Vitis platform) | Used by |
|---|---|---|
| `zynqmp_fsbl/*.c *.h *.S lscript.ld` | `zynqmp_fsbl/` | `scripts/build-fsbl.sh` |
| `zynqmp_fsbl/psu_init.c/.h` | generated for the ZCU216 from `design_1_wrapper.xsa` (same as `hw/psu_init.c`) | FSBL (clocks, DDR, MIO) |
| `zynqmp_fsbl/zynqmp_fsbl_bsp/psu_cortexa53_0/{include,lib}` | pre-built FSBL BSP (libxil, xilffs, xilpm, xilsecure, xiltimer, xilfpga) | `scripts/build-fsbl.sh` |
| `.../include/xtime_l.h` | standalone v7.7 `src/arm/ARMv8/64bit/xtime_l.h` (missing from the exported FSBL BSP; same version) | FSBL (`xfsbl_main.h`) |
| `pmufw.elf` | `zynqmp_pmufw/pmufw.elf` (built in the same workspace) | `scripts/make-bootbin.sh` (see `boot.conf`) |
| `design_1_wrapper.bit` | `hw/design_1_wrapper.bit` | `scripts/make-bootbin.sh` (PL) |
| `hw/design_1_wrapper.xsa`, `hw/xparameters-vitis.h` | `hw/`, FreeRTOS domain `bspinclude` | reference (source of `bsp/zcu216`) |

The FSBL sources and BSP are Xilinx/AMD code under the MIT licence
(SPDX headers in the files). A new hardware design means replacing these
files with the ones from the new platform and checking `bsp/zcu216`.

## Board values (bsp/zcu216/xparameters.h)

| Item | ZCU216 | BZ10V2 (for comparison) |
|---|---|---|
| Ethernet | GEM3 0xFF0E0000, RGMII | GEM3 0xFF0E0000 |
| PHY | TI DP83867 (FreeRTOS+TCP TI path sets the RGMII delays) | JL2121 / KSZ9031 |
| Console | UART0 0xFF000000, 115200 | UART0 0xFF000000 |
| System counter | 99.999001 MHz | 33.333 MHz |
| PS DDR4 | 2 GB low + 2 GB at 0x8_0000_0000 | same |
| Default IP / MAC | 192.168.1.20 / 00:0A:35:00:02:16 | 192.168.1.10 / 00:0A:35:00:01:02 |
| PL | RF data converter 0x80000000 (IRQ 121), AXI GPIO 0x80080000 | AXI DMA 0x80000000 |

Change the IP with `NET_IP=a,b,c,d` when building the platform
(`make ... ZYNQMP_BSP=zcu216 zynqmp-platform NET_IP=192,168,1,30` or
`NET_IP=... scripts/build.sh`).

## Build

From the PARAS top directory (full steps: `PARAS-ZCU216-commands.txt` in the
release, or `make help-zynqmp`):

```bash
Z="OS=FREERTOS FREERTOS_PORT=ZYNQMP ZYNQMP_BSP=zcu216"
make $Z zynqmp-platform                                  # once -> tools/freertos-zynqmp/build-zcu216
tools/freertos-zynqmp/scripts/build-fsbl.sh              # BOARD=zcu216 -> build-zcu216/boot/fsbl.elf
make $Z PARAS_CONFIG=config/ca_pva.config ZYNQMP_TASK_STACK_KB=128 \
     ZYNQMP_ROOTFS_DB=build/tifr.db capvaserver           # -> build/FREERTOS_ZYNQMP_ZCU216/
make $Z PARAS_CONFIG=config/ca_pva.config zynqmp-bootbin  # -> build/FREERTOS_ZYNQMP_ZCU216/BOOT.BIN
```

(`build-fsbl.sh` needs `BOARD=zcu216` in front when run by hand; `zynqmp-bootbin`
builds the FSBL itself if it is missing.)

**FSBL layout.** This platform is from classic Vitis, so the FSBL BSP is in
`zynqmp_fsbl_bsp/psu_cortexa53_0/` and the A53 linker script is `lscript.ld`;
`build-fsbl.sh` recognises both this and the unified (SDT) layout of the
BZ10V2.

**PMU firmware.** `boot.conf` puts `pmufw.elf` into BOOT.BIN, as the Vitis
boot image of this platform does. If the FSBL stops right after its banner,
try without it: `PMUFW=none` (make-bootbin.sh) - the FSBL then prints
"PMU-FW is not running" and continues.

**RF data converter.** PARAS does not configure the RFDC or the CLK104 clocks;
the IOC runs with the PL loaded and the RFDC idle. Access from PARAS is through
the HAL (`docs/HAL.md`) with a driver for it.

**Boot mode.** ZCU216 SW2 (boot mode) set for SD; BOOT.BIN on the FAT32 first
partition of the SD card. Console: the first of the four USB-UART ports
(115200 8N1).
