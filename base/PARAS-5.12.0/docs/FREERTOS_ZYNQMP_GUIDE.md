<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS on FreeRTOS / ZynqMP Cortex-A53

Builds PARAS for FreeRTOS on the ZynqMP application processor (BZ10V2, ZCU216) and
runs it in QEMU (`xlnx-zcu102`) first, without Vitis.

## How it fits together

| Layer | POSIX simulator (`FREERTOS_PORT=POSIX`) | ZynqMP (`FREERTOS_PORT=ZYNQMP`) |
|---|---|---|
| PARAS code, OSAL, demo mains, component selection | same | same |
| Network start-up (`FreeRTOSNetworkInit()`) | `OSAL/FreeRTOS/FreeRTOSNetworkSupport.c` (libslirp) | paras-thirdparty `zynqmp/port/paras_net.c` (GEM) |
| FreeRTOS kernel port | POSIX | Xilinx Cortex-A53 port, EL3, GIC-400 |
| FreeRTOS+TCP interface | libslirp | `xilinx_ultrascale` GEM driver |
| Compiler | host gcc | `aarch64-none-elf-gcc` |
| Database / DBD | host files | read-only archive in the image (`/paras/st.cmd`, `/paras/db`, `/paras/dbd`; demos: `/paras/ioc.db`) |
| `main()` | demo or App `main.cpp` | `OSAL/FreeRTOS/zynqmp/paras_start.cpp` (`libparas-start.a` for Apps), which calls that main (compiled as `paras_app_main`) |
| Clock | host clock | ZynqMP RTC at boot (`paras_time_init()`), SNTP (`EPICS_TS_NTP_INET`), else `timeSet` |

`make OS=FREERTOS` builds the POSIX simulator; `make OS=FREERTOS BOARD=<board>`
(`BZ10V2`, `ZCU216` or `QEMU`, any case) builds for a ZynqMP board: the board
implies `FREERTOS_PORT=ZYNQMP` and the platform `$(PARAS_THIRDPARTY)/zynqmp/build-<board>`.
The same words work in an App TOP and in paras-thirdparty (`make platform
BOARD=bz10v2`). The output folders keep their names (`build/` and `lib/`
`FREERTOS_ZYNQMP`, `FREERTOS_ZYNQMP_BZ10V2`, `FREERTOS_ZYNQMP_ZCU216`), and the
pre-5.8.0 spellings (`FREERTOS_PORT=ZYNQMP ZYNQMP_PLATFORM=...`, `TARGET=FREERTOS_ZYNQMP_BZ10V2`) still work.

The platform (kernel, TCP/IP, Xilinx BSP, linker script and the glue in
`zynqmp/port/`) is part of **paras-thirdparty** and is built there with
CMake (`make -C <paras-thirdparty> platform BOARD=...`), into
`zynqmp/build-qemu` or `zynqmp/build-<board>`. That folder contains
`paras-platform.mk`, which PARAS base includes for the target. Xilinx
`embeddedsw` (`xilinx_v2026.2`), FreeRTOS+TCP (`V4.4.2`) and Mbed TLS are
fetched at pinned versions into `paras-thirdparty/src` ([THIRD_PARTY.md](THIRD_PARTY.md)).

The build runs **from the App TOP** (an IOC made with `tools/makeApp.py`,
or paras-testioc): its `configure/RELEASE` names PARAS and paras-thirdparty
(in a PARAS site: through `RELEASE.site`), and `make OS=FREERTOS BOARD=<board>`
builds what is missing, in this order:

1. the platform in paras-thirdparty (once per board),
2. PARAS base for the target (`lib/<target>`, `include/os/<target>`,
   `cfg/<target>.mk`, and `libparas-start.a` with `main()`),
3. the App, linked with base and the platform into one image per `PROD_IOC`,
   with `iocBoot/<ioc>/st.cmd`, `db/`, `dbd/` (and the TLS identity) packed in
   as `/paras`,
4. on a real board, `BOOT.BIN` and its `notices/` folder.

| `make` in the TOP | Target (output folders) | Board | Platform folder |
|---|---|---|---|
| `OS=FREERTOS BOARD=QEMU` | `FREERTOS_ZYNQMP` | QEMU `xlnx-zcu102` | `zynqmp/build-qemu` |
| `OS=FREERTOS BOARD=BZ10V2` | `FREERTOS_ZYNQMP_BZ10V2` | BZ10V2 | `zynqmp/build-bz10v2` |
| `OS=FREERTOS BOARD=ZCU216` | `FREERTOS_ZYNQMP_ZCU216` | ZCU216 | `zynqmp/build-zcu216` |

## 1. Tools

* `aarch64-none-elf-gcc` (Arm GNU Toolchain or xPack), on `PATH`
* `qemu-system-aarch64` with the `xlnx-zcu102` machine
* `cmake`, `git`, `make`; `bootgen` for BOOT.BIN (`make -C <paras-thirdparty> bootgen`)

The folders, as a PARAS site arranges them (`./setup.sh` writes
`RELEASE.site`, which every TOP below reads; a TOP elsewhere names them in
`configure/RELEASE.local`):

```
base/PARAS-<version>/               PARAS base (base/current -> it)
thirdparty/paras-thirdparty-<v>/    platform, vendor files, fetched sources (src/)
iocs/paras-testioc-<v>/             an IOC TOP (or your own)
```

## 2. Build an IOC image (from the App TOP)

```bash
cd paras-testioc
make OS=FREERTOS BOARD=QEMU                 # QEMU: platform + base + bin/FREERTOS_ZYNQMP/testioc
make run-qemu OS=FREERTOS BOARD=QEMU IOC=testioc

make OS=FREERTOS BOARD=BZ10V2          # board: ... + bin/FREERTOS_ZYNQMP_BZ10V2/testioc.boot/BOOT.BIN
```

Set `TARGETS = LINUX FREERTOS_ZYNQMP_BZ10V2` in `configure/CONFIG_SITE` to
build several with a plain `make`. What else the TOP's `configure/CONFIG_SITE`
sets for board images:

| Variable | Default | Meaning |
|---|---|---|
| `PARAS_BASE_CONFIG` | – (base as built) | component preset for base, e.g. `config/ca_pva.config` |
| `PARAS_BASE_OPTIONS` | – | more, e.g. `PARAS_PROTO_SPVA=y` |
| `PARAS_BASE_BUILD` | `YES` | `NO`: use base as it is (read-only install) |
| `ZYNQMP_ENTROPY` | `jitter-test` (QEMU), `none` (board) | Secure PVA entropy: `trng`, `adc`, `jitter-test`, `none` |
| `ZYNQMP_TRNG_BASE` | – | AXI address of the PL TRNG for `trng` |
| `ZYNQMP_TRNG_DATA`, `_READY`, `_ENABLE`, `_GAP_US` | `0x4`, `0x0`, –, `0` | the TRNG's register layout (`docs/SPVA.md`); `entropyShow` checks its output |
| `<ioc>_IOCBOOT` | `ioc<ioc>` | the iocBoot folder packed into the image |
| `<ioc>_ID` | `iocBoot/<ioc>/id/key.pem` or `id.pem` | TLS identity for Secure PVA |

`iocBoot/<ioc>/env` (NAME=VALUE lines) and `board.hal` go into the image too.
The App's `main()` is compiled as `paras_app_main`; `libparas-start.a`
brings the network up, sets the clock and calls it with `/paras/st.cmd`.

Platform options (network address, timer frequency, GEM, heap) are CMake
settings in paras-thirdparty, e.g.
`BOARD=bz10v2 zynqmp/scripts/build.sh -DPARAS_NET_IP=10,0,0,5 -DPARAS_NET_GW=10,0,0,1`;
see `zynqmp/README.md` there. After rebuilding a platform, `make clean` in
the TOP and rebuild base (`rm -rf <PARAS>/build/<target>`).

## 3. PARAS base's own demos and tests (core developers)

```bash
make -C <paras-thirdparty> fetch platform BOARD=qemu-zcu102
make OS=FREERTOS BOARD=QEMU PARAS_THIRDPARTY=<paras-thirdparty> \
     PARAS_CONFIG=config/ca_pva.config
```

Output in `build/FREERTOS_ZYNQMP/`: `PVAServerDemo`, `PARASIOCTest`, and with
CA selected `CAServerDemo` / `CAPVAServerDemo` (ELF files). `ZYNQMP_PLATFORM`
is required: base does not know where paras-thirdparty is. The Mbed TLS
sources come from the platform's `paras-platform.mk` (`ZYNQMP_MBEDTLS_DIR`).

| Variable | Default | Meaning |
|---|---|---|
| `PARAS_CONFIG` | `config/paras.config` | component selection, as for every OS |
| `ZYNQMP_PLATFORM` | – (required) | platform build directory in paras-thirdparty |
| `ZYNQMP_ROOTFS_DB` | `Demo/db/paras_ioc_test.db` | database packed into the demo image as `/paras/ioc.db` |
| `ZYNQMP_APP_DEFINES` | – | extra `-D` options for the PARAS sources, e.g. `-DPARAS_LOG_LEVEL=3` |

## 4. Run in QEMU

```bash
EPICS=1 HOST_PVA_UDP=15076 HOST_CA_UDP=15064 \
  <paras-thirdparty>/zynqmp/scripts/run-qemu.sh build/FREERTOS_ZYNQMP/PVAServerDemo
```

The IOC shell runs on the QEMU console; quit with Ctrl-A X. QEMU's guest
network is 10.0.3.0/24 (guest 10.0.3.15).

From the host, either TCP name-server search:

```bash
EPICS_PVA_NAME_SERVERS=127.0.0.1:5075 pvxget TEST:AI
EPICS_CA_NAME_SERVERS=127.0.0.1:5064 EPICS_CA_AUTO_ADDR_LIST=NO caget TEST:AI
```

or UDP search addressed to the host's own IP:

```bash
HOSTIP=$(hostname -I | awk '{print $1}')
export EPICS_PVA_ADDR_LIST=$HOSTIP:15076 EPICS_PVA_AUTO_ADDR_LIST=NO
export EPICS_CA_ADDR_LIST=$HOSTIP:15064  EPICS_CA_AUTO_ADDR_LIST=NO
pvxget TEST:AI
caget TEST:AI
```

Why these settings (QEMU user networking only; none of this applies on the
board, where ordinary broadcast search works):

* Local PVA clients bind UDP 5076 themselves, so a search to the host's 5076
  may never reach QEMU: `HOST_PVA_UDP=15076` gives QEMU its own port.
* QEMU forwards UDP with the client's source address. A search sent to
  127.0.0.1 arrives in the guest from 127.0.0.1, which FreeRTOS+TCP drops
  (loopback source on a real interface), so address the host's own IP.
* QEMU's default guest network 10.0.2.0/24 is also VirtualBox's NAT network
  (a VirtualBox VM is itself 10.0.2.15), hence 10.0.3.0/24.
* Host TCP ports 5064/5075 must be free (stop a local IOC or simulator GUI):
  search replies tell clients to connect to those ports.

## 5. Clock

`OSAL/FreeRTOS/zynqmp/paras_start.cpp` (in `libparas-start.a`) provides `paras_time_init()`: it reads
the ZynqMP RTC (`CURRENT_TIME`, 0xFFA60010) and calibrates the PARAS clock
before the IOC starts. In QEMU the RTC starts at the host time, so records get
real timestamps from boot (`PARAS: IOC clock set from RTC: ...`).

On the BZ10V2 this works when the RTC has a battery and has been set once;
otherwise it prints `RTC not set` and the clock stays unset until `timeSet`
or a time provider. With an NTP server on the network (chrony), set
`EPICS_TS_NTP_INET=<address>` in the IOC's `env` file: `iocInit` then sets
the clock before TLS starts and keeps it in step (`docs/TIMESTAMP.md`). PVA and CA
work without a clock; records then keep timestamp 0. Build base with
`ZYNQMP_APP_DEFINES=-DPARAS_ZYNQMP_NO_RTC` to leave `paras_time_init()` to the
application.

## 6. BZ10V2 board

The board description is in `<paras-thirdparty>/zynqmp/bsp/bz10v2` (GEM3,
JL2121/KSZ9031 PHY, 33.333 MHz system counter, values from the vendor
platform). Select it with `OS=FREERTOS BOARD=BZ10V2` in the App TOP; it
gets its own platform, base and App folders, so QEMU and board builds live
side by side.

```bash
cd paras-testioc
make OS=FREERTOS BOARD=BZ10V2
#   -> bin/FREERTOS_ZYNQMP_BZ10V2/testioc                 (ELF)
#      bin/FREERTOS_ZYNQMP_BZ10V2/testioc.boot/BOOT.BIN   (FSBL + bitstream + IOC)
#      bin/FREERTOS_ZYNQMP_BZ10V2/testioc.boot/notices/   (licences: give them with the image)
```

Base's own demos for the board (core developers):
`make OS=FREERTOS BOARD=BZ10V2 PARAS_THIRDPARTY=<paras-thirdparty>`.

Network address: the default is 192.168.1.10/24, gateway 192.168.1.1. For
another one build the platform with
`NET_IP=a,b,c,d NET_GW=a,b,c,d BOARD=bz10v2 <paras-thirdparty>/zynqmp/scripts/build.sh`
(and rebuild PARAS from clean).

SD-card image, without Vitis. The vendor's boot files (FSBL sources and
pre-built BSP, bitstream `test3.bit`) are in paras-thirdparty,
`zynqmp/vendor/bz10v2`:

```bash
make -C <paras-thirdparty> bootbin BOARD=bz10v2 APP=<elf> OUT=<dir>/BOOT.BIN
#   any ELF; the App TOP calls this for each PROD_IOC. Base's demos:
#   make OS=FREERTOS BOARD=BZ10V2 ... zynqmp-bootbin -> build/FREERTOS_ZYNQMP_BZ10V2/BOOT.BIN
```

or step by step in `<paras-thirdparty>/zynqmp`:

```bash
scripts/build-fsbl.sh                         # -> build-bz10v2/boot/fsbl.elf
scripts/make-bootbin.sh                       # smoke test -> build-bz10v2/boot/BOOT.BIN
scripts/make-bootbin.sh APP=<paras-testioc>/bin/FREERTOS_ZYNQMP_BZ10V2/testioc
```

No PMU firmware goes into the image (the vendor's Vitis image has none
either; the Vitis `qemu/pmufw.elf` hangs the FSBL on the board), so the FSBL
prints "PMU-FW is not running" - expected. The FSBL leaves out NAND/QSPI/USB/TPM boot (it is built without LTO and
would not fit in OCM otherwise); SD boot is what the board uses.

`make-bootbin.sh` builds the open-source `bootgen` once if it is not on
`PATH`. Bring-up order: first `APP=build-bz10v2/smoke_test.elf` (UART
heartbeat, `nc 192.168.1.10 7` echo), then PARAS. On the console the PHY line
(`JLSemi JL2121` / `KSZ9031`, link speed) shows the network came up.

## 6a. ZCU216 board (TIFR Linac RFSoC)

Same steps as the BZ10V2 with `OS=FREERTOS BOARD=ZCU216`. The board description is
`<paras-thirdparty>/zynqmp/bsp/zcu216` (GEM3 with a TI DP83867 PHY, UART0,
99.999 MHz system counter, default IP 192.168.1.20) and the boot files
(FSBL source and BSP, PMU firmware, `design_1_wrapper.bit` with the RF data
converter) are in paras-thirdparty, `zynqmp/vendor/zcu216` (README there).

```bash
cd paras-testioc
make OS=FREERTOS BOARD=ZCU216 PARAS_BASE_OPTIONS="PARAS_PROTO_SPVA=y ZYNQMP_TASK_STACK_KB=128"
#   -> bin/FREERTOS_ZYNQMP_ZCU216/testioc.boot/BOOT.BIN (FSBL + PMU firmware + bitstream + IOC)
#      the FSBL is built on first use
```

The ZCU216 platform comes from classic Vitis; `scripts/build-fsbl.sh` handles
its FSBL layout (`zynqmp_fsbl_bsp/psu_cortexa53_0`, `lscript.ld`) as well as
the unified layout of the BZ10V2. BOOT.BIN includes the PMU firmware built
with that FSBL (`vendor/zcu216/boot.conf`); `PMUFW=none` on `make-bootbin.sh`
leaves it out.

Next to `BOOT.BIN`, the App TOP (and base's `zynqmp-bootbin`) writes `notices/` (PARAS's `LICENSE`
and `COPYRIGHT`, paras-thirdparty's notices and licence texts, newlib's
licence files from the toolchain): give it to everyone who gets the image.
The board vendor files are under the vendor's terms
([THIRD_PARTY.md](THIRD_PARTY.md)).

## 7. Notes from bring-up

* The Xilinx `XEmacPs_IntrHandler` reads the GEM interrupt status twice;
  QEMU clears it on read, so receive events were lost.
  paras-thirdparty's `zynqmp/port/xemacps_intr_paras.c` (MIT, a changed copy
  of the embeddedsw handler) reads it once (identical behaviour on hardware).
* QEMU's network back-end is attached to GEM0 (`PARAS_GEM_INDEX=0`); the GEM
  index only selects base address and interrupt, so the board build is
  unaffected.
* The Xilinx `_sbrk` is a weak symbol and was not pulled from the archive
  when linking PARAS; the platform defines its own, and the linker script
  lists the system calls in `EXTERN()`.
