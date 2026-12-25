<p align="center"><img src="../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS on Zephyr: BZ10V2 board (ZynqMP A53)

Part of paras-thirdparty (`zephyr/`, until PARAS 4.22.0 `tools/zephyr-zynqmp`
in PARAS). Zephyr boards for the BZ10V2 that boot the same way as the PARAS
FreeRTOS build (paras-thirdparty `zynqmp/`): the
vendor FSBL and bitstream in `BOOT.BIN` on the SD card, the IOC on A53-0 at
EL3, no TF-A, no PMU firmware, no Vitis.

| Board | Runs on |
|---|---|
| `bz10v2` | the BZ10V2: GEM3 Ethernet, UART0 console, 33.333 MHz system counter |
| `bz10v2_qemu` | QEMU `xlnx-zcu102` (secure=on): GEM0, 62.5 MHz counter, QEMU user networking |

Status (4.12.0): written, not yet built. The board files use Zephyr's
ZynqMP APU support (SoC `zynqmp_apu`, ARM generic timer, GIC-400, PS UART)
and its Xilinx GEM Ethernet driver. The PARAS side (OSAL, application) is
tested as described in `OSAL/Zephyr/README_ZEPHYR.md`. Bring-up order, as
for FreeRTOS: `bz10v2_qemu` first, then the board.

## What you need

* A Zephyr workspace whose tree has the ZynqMP APU SoC. It is in Zephyr
  `main` after 4.4.0 (April 2026); check with
  `ls $ZEPHYR_BASE/boards/amd/zynqmp_apu`. Zephyr SDK (aarch64 toolchain).
* For the SD card, what paras-thirdparty's `zynqmp/` already uses: its FSBL build
  (`scripts/build-fsbl.sh`, `aarch64-none-elf-gcc`) and `bootgen` (taken
  from PATH or built once by `make-bootbin.sh`).
* `qemu-system-aarch64` for `bz10v2_qemu`.

## QEMU first

From the PARAS root:

```bash
west build -b bz10v2_qemu <PARAS>/Demo/PVAServerDemo/zephyr -- -DPARAS_THIRDPARTY=<paras-thirdparty>
$PARAS_THIRDPARTY/zephyr/scripts/run-qemu.sh            # Ctrl-A X quits
```

The console shows the MDIO check, then the IOC shell:

```
PARAS: MDIO: PHY 0141:0cc2 at address 0 (devicetree: 0)
...
PARAS>
```

From the host (PVA forwarded to 5075/5076 by the script; set
`HOST_PVA_TCP` / `HOST_PVA_UDP` if a local IOC holds them):

```bash
EPICS_PVA_ADDR_LIST=127.0.0.1 EPICS_PVA_AUTO_ADDR_LIST=NO pvxget TEST:AI
```

## The board

```bash
west build -b bz10v2 <PARAS>/Demo/PVAServerDemo/zephyr -- -DPARAS_THIRDPARTY=<paras-thirdparty>
$PARAS_THIRDPARTY/zephyr/scripts/make-bootbin.sh        # -> build/BOOT.BIN
```

Copy `build/BOOT.BIN` to the first (FAT32) partition of the SD card, boot
mode SD, console on UART0 at 115200. The IOC is at 192.168.1.10/24
(gateway 192.168.1.1), as the vendor echo server and the FreeRTOS build.
`make-bootbin.sh` is the FreeRTOS one (FSBL from paras-thirdparty `zynqmp/vendor/bz10v2`, the
vendor bitstream, the image on A53-0 at EL3); `FSBL=`, `BIT=`, `PMUFW=` and
`OUT=` work as there.

### Check on the first boot: the PHY address

The FreeRTOS build finds the PHY (JLSemi JL2121 or Micrel KSZ9031) on the
MDIO bus by itself. Zephyr's PHY driver takes the address from the
devicetree (default 0), so the image scans the bus at start and prints:

```
PARAS: MDIO: PHY 937c:xxxx at address 3 (devicetree: 0)  <- set BZ10V2_PHY_ADDR, see bz10v2.dts
```

If the addresses differ, rebuild with the one printed:

```bash
west build -b bz10v2 <PARAS>/Demo/PVAServerDemo/zephyr -- -DPARAS_THIRDPARTY=<paras-thirdparty> -p -- -DDTS_EXTRA_CPPFLAGS="-DBZ10V2_PHY_ADDR=3"
```

Then put that number in `boards/paras/bz10v2/bz10v2.dts` (`BZ10V2_PHY_ADDR`)
so every build has it.

### Address, MAC, database

```bash
west build -b bz10v2 <PARAS>/Demo/PVAServerDemo/zephyr -- -DPARAS_THIRDPARTY=<paras-thirdparty> -- \
    -DCONFIG_NET_CONFIG_MY_IPV4_ADDR=\"10.1.2.3\" -DCONFIG_NET_CONFIG_MY_IPV4_GW=\"10.1.2.1\" \
    -DPARAS_DB=tests/scanner_test.db
```

(HAL device support with a board file, e.g. the AXI DMA example, needs the
board file in the image; not available on Zephyr yet.)

The defaults are in `Demo/PVAServerDemo/zephyr/boards/bz10v2.conf`. The MAC
is `local-mac-address` in `bz10v2.dts` (the FreeRTOS default,
00:0a:35:00:01:02): give each board its own.

## How it differs from the FreeRTOS board build

| | FreeRTOS (paras-thirdparty `zynqmp/`) | Zephyr (paras-thirdparty `zephyr/`) |
|---|---|---|
| Kernel, EL | Xilinx A53 port, runs at EL3 | Zephyr sets up EL3, runs at secure EL1 |
| Counter frequency | `PARAS_CNTFRQ_HZ`, written by boot.S | `CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC`, written by Zephyr at EL3 |
| Ethernet | FreeRTOS+TCP `xilinx_ultrascale`, patched for the JL2121 | Zephyr `xlnx,gem` driver; generic IEEE PHY driver |
| PHY address | detected | devicetree; checked and printed at boot |
| Cache and DMA | Xilinx BSP | driver flushes/invalidates buffers; descriptor rings in `__nocache` memory |
| Database, DBD | ustar archive in the image, `/paras/...` | embedded in the image, loaded from memory |
| Boot image | `make-bootbin.sh` | the same script |

Why secure EL1 and not non-secure EL1 like Zephyr's own `zynqmp_apu` board:
that board expects TF-A, which also moves the GIC interrupts to the
non-secure group and answers PSCI calls. Without TF-A, interrupts stay in
the secure group, so Zephyr stays secure, and PSCI is disabled in the
devicetree.

The JL2121's vendor sequence is standard IEEE auto-negotiation plus LED
settings; the generic PHY driver does the first part. The LEDs may
therefore show the PHY's default pattern.

## First build: what to check

1. **`&{/psci}`** in `bz10v2-common.dtsi` assumes the PSCI node is at the
   devicetree root in `zynqmp_a53.dtsi`. If dtc stops there, disable the node
   by its label instead.
2. **Header `zephyr/dt-bindings/ethernet/xlnx_gem.h`** (the
   `XLNX_GEM_*` constants used by Zephyr's own `zynqmp.dtsi`): adjust the
   include if your tree names it differently.
3. **GEM driver on the A53.** Its header notes that only 32-bit buffer
   addresses are supported, so the APU "may not be fully supported". All of
   the board's RAM used here is below 4 GiB, which is what that needs.
4. **Unknown Kconfig symbols** in `bz10v2_defconfig` or the application's
   `boards/bz10v2.conf` stop the build; rename or drop them.
5. **Clock divisors.** The driver sets GEM3's TX clock per link speed from
   `clock-frequency` (IO PLL, 1499984988 Hz); check the link at 1 Gbit/s
   and at 100 Mbit/s.

## Files

| File | Contents |
|---|---|
| `boards/paras/bz10v2/board.yml` | the two boards on SoC `zynqmp_apu` |
| `boards/paras/bz10v2/bz10v2-common.dtsi` | DDR, UART0, console, PSCI off |
| `boards/paras/bz10v2/bz10v2.dts` / `bz10v2_qemu.dts` | GEM3 / GEM0, MDIO, PHY |
| `boards/paras/bz10v2/*_defconfig` | counter frequency, caches, no-cache memory, FPU |
| `scripts/run-qemu.sh` | QEMU via `../zynqmp/scripts/run-qemu.sh` |
| `scripts/make-bootbin.sh` | SD-card image via `../zynqmp/scripts/make-bootbin.sh` |

## Licences

A Zephyr `BOOT.BIN` contains Zephyr (Apache-2.0), the PARAS core, the vendor
FSBL with FatFs and the bitstream (paras-thirdparty's THIRD_PARTY_NOTICES.md
sections 3, 4 and 10). Give it together with the PARAS notices (`make ... zynqmp-notices` writes
them to `build/FREERTOS_ZYNQMP*/notices/`) and Zephyr's own `LICENSE` from the
Zephyr tree you built with.
