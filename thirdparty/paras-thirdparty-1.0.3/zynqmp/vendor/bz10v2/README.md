# BZ10V2 vendor boot files

Files taken unchanged from the board vendor's Vitis platform for the BZ10V2
(FreeRTOS lwIP echo-server workspace, `platform/`), so the SD-card image can be
made without Vitis. Only what the boot needs is kept.

| File | From (vendor workspace) | Used by |
|---|---|---|
| `zynqmp_fsbl/*.c *.h *.S lscript_a53.ld` | `platform/zynqmp_fsbl/` | `scripts/build-fsbl.sh` |
| `zynqmp_fsbl/psu_init.c/.h` | generated for this board from `test3.xsa` | FSBL (clocks, DDR, MIO) |
| `zynqmp_fsbl/zynqmp_fsbl_bsp/{include,lib,Xilinx.spec}` | pre-built FSBL BSP | `scripts/build-fsbl.sh` |
| `pmufw.elf` | `platform/resources/zynqmp_fsbl/qemu/pmufw.elf` | not used (see below) |
| `test3.bit` | `platform/hw/sdt/test3.bit` | `scripts/make-bootbin.sh` (PL) |
| `hw/test3.xsa`, `hw/pcw.dtsi`, `hw/system-top.dts` | `platform/hw/` | reference (source of `bsp/bz10v2`) |

The FSBL sources and BSP are Xilinx/AMD code under the MIT licence
(SPDX headers in the files). A new hardware design means replacing these
files with the ones from the new platform and checking `bsp/bz10v2`.

```bash
scripts/build-fsbl.sh            # -> build-bz10v2/boot/fsbl.elf
scripts/make-bootbin.sh          # smoke test -> build-bz10v2/boot/BOOT.BIN
```

**PMU firmware:** the BZ10V2 boots without one, like the vendor's working
Vitis image, so `make-bootbin.sh` leaves it out. The FSBL then prints
"PMU-FW is not running, certain applications may not be supported." - harmless
for PARAS. The bundled `pmufw.elf` (the Vitis `qemu/` copy) hangs the FSBL
right after its banner on the board; it is kept only for reference
(`PMUFW=vendor/bz10v2/pmufw.elf` to try it).
