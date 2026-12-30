<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS on RTEMS 7: Installation, Testing and Running Guide

This guide takes a fresh Ubuntu machine (or VM) to a running PARAS PVA server on RTEMS 7, emulated in QEMU as a Xilinx Zynq UltraScale+ MPSoC (ZCU102 model), reachable from pvxs clients on the host. It records the exact path that was used and verified, including the problems hit along the way and their fixes.

| Component | Version / setting used |
|---|---|
| Host | Ubuntu (VirtualBox VM) |
| RTEMS | 7 (`main` branch) |
| Toolchain | `aarch64-rtems7`: GCC 15.2.0, binutils 2.47, GDB 17.2, newlib 7d4336cf |
| BSP | `aarch64/zynqmp_qemu` (Cortex-A53, LP64) |
| Network stack | rtems-libbsd, built by the RTEMS Source Builder (RSB) |
| Emulator | `qemu-system-aarch64 -machine xlnx-zcu102` |
| PARAS | V17 with the RTEMS Classic API OSAL (`OS=RTEMS`) |
| Test client | pvxs (`pvxlist`, `pvxget`, `pvxmonitor`, `pvxput`) |

## 1. Directory layout

The paths below are used throughout. Adjust them if yours differ, but keep the install prefix consistent everywhere.

| Path | Contents |
|---|---|
| `~/Project/development/rtems/src/rsb` | RTEMS Source Builder (RSB) |
| `~/Project/development/rtems/src/rtems` | RTEMS kernel sources (contains `waf`) |
| `~/rtems/7` | Install prefix: toolchain, BSP, libbsd |
| `~/Project/pvxs` | pvxs (PVA client tools) |
| `.../PARAS_V17_BI_BO_Hardened/PVAProject` | PARAS source tree |

Add the toolchain to `PATH` in every shell you build in (or put it in `~/.bashrc`):

```sh
export PATH=$HOME/rtems/7/bin:$PATH
```

## 2. Host prerequisites

```sh
sudo apt update
sudo apt install build-essential g++ git python3 python3-dev python-is-python3 \
    bison flex texinfo unzip pax libncurses-dev zlib1g-dev pkg-config \
    qemu-system-arm
```

`qemu-system-arm` provides `qemu-system-aarch64` on Ubuntu. Check with `qemu-system-aarch64 --version`.

## 3. Build the toolchain with the RTEMS Source Builder

Clone RSB and check that the host has everything it needs:

```sh
mkdir -p ~/Project/development/rtems/src
cd ~/Project/development/rtems/src
git clone https://gitlab.rtems.org/rtems/tools/rtems-source-builder.git rsb
cd rsb
./source-builder/sb-check
```

`sb-check` should end with `Environment is ok`. Install whatever it reports as missing.

Build the AArch64 toolchain. This downloads and builds dtc, GDB, binutils, GCC with newlib, and rtems-tools; it took about two hours on the reference VM and installs about 2.4 GB:

```sh
cd ~/Project/development/rtems/src/rsb/rtems
../source-builder/sb-set-builder --prefix=$HOME/rtems/7 7/rtems-aarch64
```

A successful build ends with RSB installing the staging area into the prefix (`installing: 7/rtems-aarch64 -> /home/<you>/rtems/7`). RSB writes a log file (`rsb-log-*.txt`) in the current directory; if the build fails, the end of that file shows the failing package.

Verify:

```sh
export PATH=$HOME/rtems/7/bin:$PATH
aarch64-rtems7-gcc --version
```

**Note:** `7/rtems-aarch64` builds the tools only. It does not build the RTEMS kernel or a BSP; that is the next section.

## 4. Build the RTEMS kernel and BSP

The kernel is a separate repository from RSB. (Running `./waf` inside `rsb/rtems` fails with "No such file or directory": that directory only holds RSB build-set configs.)

```sh
cd ~/Project/development/rtems/src
git clone https://gitlab.rtems.org/rtems/rtos/rtems.git
cd rtems
git branch --show-current        # main = RTEMS 7, matches the toolchain
```

List the AArch64 BSPs:

```sh
./waf bsplist | grep aarch64
```

The relevant ones are `aarch64/zynqmp_qemu` (ZynqMP in QEMU, used here) and `aarch64/zynqmp_apu` (real Zynq UltraScale+ hardware). Note that the names are `zynqmp_*`, not `xilinx_zynqmp_*`. Quote patterns passed to `--rtems-bsps` so the shell does not expand `*`.

Create `config.ini`. Only the settings that differ from the defaults are needed:

```sh
cat > config.ini << 'EOF'
[aarch64/zynqmp_qemu]
RTEMS_POSIX_API = True
BUILD_SAMPLES = True
BUILD_TESTS = False
EOF
```

`RTEMS_POSIX_API = True` is required: rtems-libbsd and PARAS both depend on it. Leave `RTEMS_SMP` off for a first bring-up.

Build and install into the same prefix as the toolchain:

```sh
./waf configure --prefix=$HOME/rtems/7
./waf
./waf install
```

## 5. First test: hello world in QEMU

```sh
qemu-system-aarch64 -no-reboot -nographic -serial mon:stdio \
  -machine xlnx-zcu102 -m 4096 \
  -kernel build/aarch64/zynqmp_qemu/testsuites/samples/hello.exe
```

Expected output:

```
*** BEGIN OF TEST HELLO WORLD ***
*** TEST BUILD: RTEMS_POSIX_API
Hello World
*** END OF TEST HELLO WORLD ***
[ RTEMS shutdown ]
```

The `[ RTEMS shutdown ]` block is normal: the sample calls `exit()`. Quit QEMU with **Ctrl-A**, then **x**.

Optionally run `ticker.exe` from the same directory: three tasks print timestamps at different intervals for about 35 seconds, which confirms the clock tick and scheduling.

## 6. Build rtems-libbsd (network stack)

Build libbsd with RSB against the installed BSP:

```sh
cd ~/Project/development/rtems/src/rsb/rtems
../source-builder/sb-set-builder --prefix=$HOME/rtems/7 \
  --target=aarch64-rtems7 \
  --with-rtems-bsp=aarch64/zynqmp_qemu \
  7/rtems-libbsd
```

It finishes with `installing: 7/rtems-libbsd -> /home/<you>/rtems/7`. If RSB cannot find `7/rtems-libbsd`, list `7/` to see the build-set name in your RSB revision.

**Rebuild order:** if you rebuild the BSP (for example with different `config.ini` options), rebuild libbsd afterwards too.

## 7. Host network: the TAP interface

QEMU's default user-mode network (NAT) does not let the host connect to the target and does not pass the PVA UDP search broadcasts (port 5076). PARAS therefore uses a TAP interface: the host gets `192.168.100.1` and the target `192.168.100.10` on the same /24.

Save this as `~/bin/qtap-up.sh` and run it after every VM reboot (TAP interfaces do not survive a reboot):

```sh
#!/bin/sh
sudo ip tuntap add dev qtap0 mode tap user "$USER" 2>/dev/null
sudo ip addr flush dev qtap0
sudo ip addr add 192.168.100.1/24 brd + dev qtap0
sudo ip link set qtap0 up
```

```sh
chmod +x ~/bin/qtap-up.sh
~/bin/qtap-up.sh
ip -4 addr show qtap0
```

The output **must** contain `brd 192.168.100.255`.

**Important:** without `brd +`, Linux gives `qtap0` no broadcast address. pvxs then sends its automatic searches on this interface to `192.168.100.1`, which is the host itself, so clients never find the target. In the reference setup this made `pvxmonitor` wait silently, while `pvxget` only worked because `EPICS_PVA_ADDR_LIST` happened to be set in that terminal.

## 8. Network test application (netcheck)

Before building PARAS, a small application confirms that libbsd, the cgem Ethernet driver and the TAP link work. Its source is in Appendix A.

```sh
mkdir -p ~/Project/development/rtems/src/netcheck
cd ~/Project/development/rtems/src/netcheck
# create init.c and Makefile from Appendix A
make
```

Run it with the TAP network (the QEMU command is explained in section 10):

```sh
qemu-system-aarch64 -no-reboot -nographic -serial mon:stdio \
  -machine xlnx-zcu102 -m 4096 \
  -net nic,model=cadence_gem -net nic,model=cadence_gem \
  -net nic,model=cadence_gem \
  -net nic,model=cadence_gem,netdev=net0 \
  -netdev tap,id=net0,ifname=qtap0,script=no,downscript=no \
  -kernel netcheck.exe
```

The boot log lists the device probe (four `cgem` interfaces with Marvell PHYs), then `Network up: cgem3 192.168.100.10/24, gw 192.168.100.1` and the `SHLL [/] #` prompt.

Checks:

| Where | Command | Expected |
|---|---|---|
| Target shell | `ifconfig cgem3` | `inet 192.168.100.10 netmask 0xffffff00 broadcast 192.168.100.255`, `status: active` |
| Target shell | `netstat -rn` | `default 192.168.100.1`, the `192.168.100.0/24` subnet route, and `192.168.100.10` via `lo0` |
| Host | `ping 192.168.100.10` | replies, `ttl=64` |

The following boot messages are harmless under QEMU: `hub 0 is not connected to host network`, `cgemN: could not retrieve pclk/hclk`, and `pcib0: could not get MSI0 interrupt` / `device_attach: pcib0 attach returned 2`.

## 9. Build PARAS for RTEMS

Unpack the PARAS archive that contains the RTEMS port and build:

```sh
tar -xf PARAS_V17_RTEMS.tar.xz
cd PARAS_V17_BI_BO_Hardened/PVAProject
make OS=RTEMS
file build/RTEMS/PVAServerDemo
```

Expected: `ELF 64-bit LSB executable, ARM aarch64, ... statically linked, with debug_info`.

### 9.1 Build variables

| Variable | Default | Purpose |
|---|---|---|
| `RTEMS_PREFIX` | `$HOME/rtems/7` | install prefix of tools, BSP and libbsd |
| `RTEMS_VERSION` | `7` | toolchain triplet `aarch64-rtems7` |
| `RTEMS_ARCH` | `aarch64` | architecture |
| `RTEMS_BSP` | `zynqmp_qemu` | BSP; the build looks for `$(RTEMS_PREFIX)/lib/pkgconfig/aarch64-rtems7-<BSP>.pc` |
| `RTEMS_ROOTFS_DB` | `tests/db/paras_all_records.db` | database packed into the target image |
| `RTEMS_APP_DEFINES` | (empty) | extra `-D` definitions, see 9.2 |

Example: `make OS=RTEMS RTEMS_ROOTFS_DB=tests/db/scanner_test.db`

### 9.2 Compile-time settings

Pass these through `RTEMS_APP_DEFINES`, for example `make OS=RTEMS RTEMS_APP_DEFINES='-DPARAS_RTEMS_TASK_PRIO=110'`. String values need escaped quotes: `RTEMS_APP_DEFINES='-DPARAS_RTEMS_IPADDR=\"10.0.0.5\"'`.

| Macro | Default | Meaning |
|---|---|---|
| `PARAS_RTEMS_IFNAME` | `"cgem3"` | network interface (QEMU zcu102: GEM3) |
| `PARAS_RTEMS_IPADDR` | `"192.168.100.10"` | target address |
| `PARAS_RTEMS_NETMASK` | `"255.255.255.0"` | netmask |
| `PARAS_RTEMS_GATEWAY` | `"192.168.100.1"` | default route (`""` for none) |
| `PARAS_RTEMS_BEACON` | `"192.168.100.255"` | `EPICS_PVAS_BEACON_ADDR_LIST` |
| `PARAS_RTEMS_TASK_PRIO` | `120` | priority of every PARAS task and of `Init` (1 is highest); keep it below the libbsd threads |
| `PARAS_RTEMS_TASK_STACK_BYTES` | `32768` | default task stack |
| `PARAS_RTEMS_TASK_MIN_STACK_BYTES` | `32768` | minimum for every task stack (see 12) |
| `PARAS_LOG_LEVEL` | `1` (WARN) | log level: 0 ERROR, 1 WARN, 2 INFO, 3 DEBUG, 4 TRACE, 5 off |

All PARAS messages go through the log (`PVA_LOG` in C++, `paras_log()` in C), so the level decides what reaches the console. The default shows errors and warnings only. `PARAS_LOG_LEVEL` is also a make variable for every OS: `make clean && make OS=RTEMS PARAS_LOG_LEVEL=2` shows start-up, network and record-loading messages. At level 2 and above every beacon is printed as well, which buries the IOC shell, so use it for diagnosis only.

### 9.3 What the RTEMS build contains

| File | Role |
|---|---|
| `OSAL/RTEMS/OSALTaskRtems.cpp` | tasks: `rtems_task_create/start`, end with `rtems_task_exit()`; `join()` via semaphore |
| `OSAL/RTEMS/OSALMutexRtems.cpp` | Classic binary semaphore with priority inheritance (also the recursive mutex) |
| `OSAL/RTEMS/OSALEventRtems.cpp` | simple binary semaphore; signals coalesce, ISR-safe release |
| `OSAL/RTEMS/OSALTimerEventRtems.cpp` | periodic/one-shot waits via semaphore timeout to the next deadline |
| `OSAL/RTEMS/OSALTimeRtems.cpp` | time provider, else the RTEMS time of day once set |
| `OSAL/Linux/OSALSocketLinux.cpp` | sockets, reused unchanged (libbsd is a BSD stack) |
| `Shell/Console/LinuxConsole.cpp` | IOC shell console on stdin/stdout |
| `Demo/PVAServerDemo/rtems_init.c` | `Init` task, RTEMS and libbsd configuration, network, root file system |
| `OSAL/RTEMS/README_RTEMS.md` | design notes for the port |

At boot, `Init` starts libbsd, configures the interface, unpacks an embedded tar image into the in-memory file system (`/paras/ioc.db` and `/paras/parasSupport.dbd`), sets the beacon address list and calls PARAS `main()`. The tick is 1 ms.

## 10. Run PARAS

Make sure `qtap0` is up with its broadcast address (section 7), then:

```sh
qemu-system-aarch64 -no-reboot -nographic -serial mon:stdio \
  -machine xlnx-zcu102 -m 4096 \
  -net nic,model=cadence_gem -net nic,model=cadence_gem \
  -net nic,model=cadence_gem \
  -net nic,model=cadence_gem,netdev=net0 \
  -netdev tap,id=net0,ifname=qtap0,script=no,downscript=no \
  -kernel build/RTEMS/PVAServerDemo
```

Why four NICs: QEMU assigns `-net nic` entries to GEM0 to GEM3 in order, and the ZCU102 configuration uses GEM3 (`cgem3`, MAC `52:54:00:12:34:59`). Only the fourth NIC is connected to the TAP device.

Boot sequence on the console:

1. libbsd device probe
2. a warning that the IOC clock is not set (expected; QEMU has no RTC time)
3. the IOC shell prompt (`paras>`)

With the default log level (WARN), that is all. Built with `PARAS_LOG_LEVEL=2`, the console also shows `*** PARAS PVAServerDemo on RTEMS ***`, `PARAS: cgem3 192.168.100.10/255.255.255.0 gw 192.168.100.1`, each record as it loads, and `PVA Server started`.

Set the clock so records get real timestamps. On the host run `date +%s`, then in the IOC shell:

```
timeSet <seconds>
```

To stop PARAS, type `exit` in the IOC shell: it stops the scanner and the PVA transport, RTEMS shuts down, and QEMU exits (because of `-no-reboot`). Ctrl-C and Ctrl-Z do **not** stop it: with `-serial mon:stdio` they are passed to the target as ordinary characters, and RTEMS has no process to signal. If the target hangs, quit QEMU with **Ctrl-A**, then **x**.

## 11. Test with pvxs

From the pvxs tools directory on the host (e.g. `~/Project/pvxs/bin/linux-x86_64`). With `brd +` set on `qtap0`, pvxs finds the target automatically. To force the search onto the TAP subnet only:

```sh
export EPICS_PVA_ADDR_LIST=192.168.100.255
export EPICS_PVA_AUTO_ADDR_LIST=NO
```

These exports apply only to the current terminal.

| Test | Command | Verified result |
|---|---|---|
| Discovery | `./pvxlist` | `192.168.100.10:5075` |
| GET | `./pvxget TEST:AI` | full NTScalar; `value = 12.5`, `alarm.severity = 2`, `alarm.status = 3`, `alarm.message = "HIHI"` (12.5 is above `highAlarmLimit = 10`) |
| MONITOR | `./pvxmonitor TEST:AI` | initial value, then updates when the record processes |
| PUT | `./pvxput <record> <value>` | write path and record processing (use an output record from the database) |

`timeStamp.secondsPastEpoch = 0` means the IOC clock has not been set: use `timeSet` (section 10). Before the clock is set, the OSAL deliberately reports no time instead of the RTEMS default date (1988).

For client-side diagnostics, add `-d`, e.g. `./pvxmonitor -d TEST:AI 2>&1 | head -60`. The line `Searching to 192.168.100.255:5076` confirms the search goes to the target's subnet.

## 12. Troubleshooting

Every entry below was hit during the reference bring-up.

| Symptom | Cause | Fix |
|---|---|---|
| `./waf: No such file or directory` | running in `rsb/rtems` (RSB configs) | clone the kernel repo and run `waf` in `src/rtems` (section 4) |
| `git clone ... destination path 'rtems' already exists` | the kernel is already cloned | use it; `git pull` to update |
| `waf bspdefaults` prints nothing for `xilinx_zynqmp.*` | wrong name | BSPs are `aarch64/zynqmp_*` (`./waf bsplist`) |
| link error: `undefined reference to rtems_bdbuf_configuration` | libbsd's BSP configuration includes the SD/MMC controllers, and the RTEMS shell's block commands use the buffer cache | add `#define CONFIGURE_APPLICATION_NEEDS_LIBBLOCK` to the application configuration (already in `rtems_init.c` and netcheck) |
| `[zone: mbuf_cluster] kern.ipc.nmbclusters limit reached` | all four GEMs brought up (e.g. by dhcpcd on every interface), each filling its RX ring | bring up only `cgem3`; enlarge the pool with `RTEMS_BSD_CONFIG_DOMAIN_PAGE_MBUFS_SIZE` (32 MiB) |
| compile error: `char **` from `const char * const*` in `rtems_dhcpcd_config` | libbsd declares `argv` as `char **` | use `static char *argv[]` |
| dhcpcd: `ipv4_addroute: File exists` | kernel already added the subnet route | harmless |
| dhcpcd: `timed out` / `IPv4LL timeout` | no IPv6 or link-local on the network | harmless; or add `-4` and `--noipv4ll` |
| ping works with user-mode networking only to `10.0.2.2` | QEMU NAT answers only its gateway | use TAP for host-to-target traffic |
| `pvxlist` / `pvxget` / `pvxmonitor` find nothing, and `-d` shows `Searching to 192.168.100.1:5076` | `qtap0` has no broadcast address | recreate the address with `brd +` (section 7) |
| `-d` also shows `Searching to 10.0.2.255:5076` | environment variables not set in this terminal | export them (section 11) or rely on `brd +` |
| a task with a small stack hangs or crashes when sending | libbsd runs the whole FreeBSD TCP/IP send path on the calling task's stack; FreeRTOS-sized stacks (e.g. the 8 KiB monitor sender) are too small | the RTEMS OSAL raises every task to at least 32 KiB (`PARAS_RTEMS_TASK_MIN_STACK_BYTES`) |
| record timestamps are 0 | IOC clock not set | `timeSet <seconds>` in the IOC shell |
| Ctrl-C / Ctrl-Z do nothing; the IOC keeps running after the shell exits | the serial console passes them to the target as characters; older builds only stopped the shell on `exit` | use `exit` in the IOC shell (current build shuts down and QEMU exits), or Ctrl-A then x |
| console flooded with `===== PVA Beacon =====` | built with `PARAS_LOG_LEVEL` 2 or higher | `make clean && make OS=RTEMS` without it |
| no start-up or record-loading messages | default log level is WARN | build with `PARAS_LOG_LEVEL=2` |

To find stack problems, uncomment `CONFIGURE_STACK_CHECKER_ENABLED` in `rtems_init.c` and rebuild: RTEMS then reports the task that overflowed. On RTEMS, `currentTaskStackHighWaterBytes()` returns 0; use `rtems_stack_checker_report_usage()` instead.

## 13. Moving to real hardware

For a Zynq UltraScale+ board, build the BSP and libbsd for `aarch64/zynqmp_apu` instead of `zynqmp_qemu`, and build PARAS with `RTEMS_BSP=zynqmp_apu`. Before the first boot, check in `config.ini` that the console UART and memory layout match the board (Vivado design / schematic), check which GEM carries the Ethernet port and set `PARAS_RTEMS_IFNAME` to match, and provide a real time source through `paras_time_init()` or `setTimeProvider()`.

## Appendix A. netcheck sources

`init.c`:

```c
/*
 * PARAS bring-up: minimal rtems-libbsd network check for aarch64/zynqmp_qemu.
 * Brings up lo0, sets a static IPv4 address on cgem3, then drops into a shell.
 */
#include <stdio.h>
#include <stdlib.h>

#include <rtems.h>
#include <rtems/bsd/bsd.h>
#include <rtems/console.h>
#include <rtems/shell.h>
#include <machine/rtems-bsd-commands.h>

static void Init(rtems_task_argument arg)
{
  rtems_status_code sc;

  (void)arg;
  printf("\n*** PARAS libbsd network check ***\n");

  sc = rtems_bsd_initialize();
  if (sc != RTEMS_SUCCESSFUL) {
    printf("rtems_bsd_initialize failed: %d\n", (int)sc);
    exit(1);
  }

  rtems_bsd_ifconfig_lo0();

  /* Only cgem3 is wired to QEMU's network backend (TAP qtap0 on the host,
   * 192.168.100.1/24). Static address; the other GEMs stay down. */
  static char *ifcfg_argv[] = {
    "ifconfig", "cgem3", "inet", "192.168.100.10",
    "netmask", "255.255.255.0", NULL
  };
  static char *route_argv[] = {
    "route", "add", "default", "192.168.100.1", NULL
  };

  if (rtems_bsd_command_ifconfig(6, ifcfg_argv) != 0) {
    printf("ifconfig cgem3 failed\n");
  }
  if (rtems_bsd_command_route(4, route_argv) != 0) {
    printf("route add default failed\n");
  }

  printf("Network up: cgem3 192.168.100.10/24, gw 192.168.100.1\n");
  rtems_shell_init("SHLL", 32 * 1024, 1, CONSOLE_DEVICE_NAME,
                   false, true, NULL);
  exit(0);
}

/* ---- libbsd configuration ---- */
#define RTEMS_BSD_CONFIG_NET_PF_UNIX
#define RTEMS_BSD_CONFIG_DOMAIN_PAGE_MBUFS_SIZE (32 * 1024 * 1024)
#define RTEMS_BSD_CONFIG_BSP_CONFIG
#define RTEMS_BSD_CONFIG_INIT
#include <machine/rtems-bsd-config.h>

/* ---- shell configuration ---- */
#define CONFIGURE_SHELL_COMMANDS_INIT
#include <rtems/netcmds-config.h>
#define CONFIGURE_SHELL_USER_COMMANDS \
  &rtems_shell_ARP_Command,           \
  &rtems_shell_IFCONFIG_Command,      \
  &rtems_shell_NETSTAT_Command,       \
  &rtems_shell_PING_Command,          \
  &rtems_shell_ROUTE_Command
#define CONFIGURE_SHELL_COMMANDS_ALL
#include <rtems/shellconfig.h>

/* ---- RTEMS configuration ---- */
#define CONFIGURE_APPLICATION_NEEDS_CLOCK_DRIVER
#define CONFIGURE_APPLICATION_NEEDS_CONSOLE_DRIVER
#define CONFIGURE_APPLICATION_NEEDS_LIBBLOCK
#define CONFIGURE_MAXIMUM_FILE_DESCRIPTORS 64
#define CONFIGURE_UNLIMITED_OBJECTS
#define CONFIGURE_UNIFIED_WORK_AREAS
#define CONFIGURE_MAXIMUM_USER_EXTENSIONS 1
#define CONFIGURE_INIT_TASK_STACK_SIZE (32 * 1024)
#define CONFIGURE_INIT_TASK_ATTRIBUTES RTEMS_FLOATING_POINT
#define CONFIGURE_RTEMS_INIT_TASKS_TABLE
#define CONFIGURE_INIT
#include <rtems/confdefs.h>
```

`Makefile` (the command line under `netcheck.exe:` must start with a tab):

```make
RTEMS_PREFIX ?= $(HOME)/rtems/7
BSP_PC       := $(RTEMS_PREFIX)/lib/pkgconfig/aarch64-rtems7-zynqmp_qemu.pc

CC      := aarch64-rtems7-gcc
CFLAGS  := $(shell pkg-config --cflags $(BSP_PC)) -O2 -g -Wall
LDFLAGS := $(shell pkg-config --libs $(BSP_PC))

netcheck.exe: init.c
	$(CC) $(CFLAGS) $< -o $@ $(LDFLAGS) -lbsd -lm

clean:
	rm -f netcheck.exe
```
