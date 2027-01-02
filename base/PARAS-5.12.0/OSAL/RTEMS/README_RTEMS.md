<p align="center"><img src="../../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS on RTEMS

`OS=RTEMS` builds PARAS (PVA server, IOC, shell) on RTEMS 7 with the native
Classic API and the rtems-libbsd network stack. The reference target is the
`aarch64/zynqmp_qemu` BSP in QEMU (`-machine xlnx-zcu102`).

    make OS=RTEMS                       # RTEMS_PREFIX=$HOME/rtems/7, zynqmp_qemu
    make OS=RTEMS RTEMS_ROOTFS_DB=tests/db/scanner_test.db

Requirements in `RTEMS_PREFIX`: the `aarch64-rtems7` tools, the BSP (built
with `RTEMS_POSIX_API = True`) and rtems-libbsd for that BSP.

## Why the port looks the way it does

RTEMS blocks a task inside the kernel for every wait: Classic semaphores,
libbsd socket calls and termios console reads. So, unlike the uC/OS-III
simulator, no call needs polling, and the OSAL maps straight onto kernel
objects.

## Files

| File | Uses |
|---|---|
| `OSALTaskRtems.cpp` | `rtems_task_create/start`; heap context with the function; the task ends with `rtems_task_exit()` and RTEMS reclaims TCB and stack; `join()` waits on a counting semaphore |
| `OSALMutexRtems.cpp` | Classic binary semaphore with priority inheritance (nests, so it also serves `createRecursiveMutex()`) |
| `OSALEventRtems.cpp` | simple binary semaphore: count saturates at 1, release is ISR-safe |
| `OSALTimerEventRtems.cpp` | wake-up semaphore obtained with a timeout to the next deadline; same phase, overrun and stop behaviour as FreeRTOS / uC/OS-III |
| `OSALTimeRtems.cpp` | time provider → RTEMS time of day once set (`rtems_clock_get_realtime`, ns resolution); `setCurrentTime()` = `clock_settime()` |
| `OSALRtems.h` | internal helpers: priority, stack, tick conversion, object names, semaphore creation |
| `../Linux/OSALSocketLinux.cpp` | sockets: libbsd is a BSD stack, so the Linux backend is used unchanged |
| `../../Shell/Console/LinuxConsole.cpp` | shell console: stdin/stdout; reads block in termios |
| `../../Demo/PVAServerDemo/rtems_init.c` | `Init` task, libbsd and RTEMS configuration, network set-up, root file system |

`LogMutex` stays `std::mutex`: on RTEMS it is a kernel-backed mutex.

## Start-up

`Init` (`rtems_init.c`):

1. `rtems_bsd_initialize()`, `lo0`, then a static IPv4 address and default
   route on the configured interface;
2. unpacks the embedded tar image into the in-memory file system:
   `/paras/ioc.db` (from `RTEMS_ROOTFS_DB`) and `/paras/parasSupport.dbd`
   (the DBD generated for this build);
3. sets `EPICS_PVAS_BEACON_ADDR_LIST` to the subnet broadcast;
4. calls `main(3, {"PVAServerDemo", "/paras/ioc.db", "/paras/parasSupport.dbd"})`.

`main()` (RTEMS branch) registers support, loads DBD and database, calls
`paras_time_init()`, starts the server and the IOC shell task and runs the
server loop. The shell's `exit` stops the scanner and the PVA transport and
returns from `main()`; `Init` then calls `exit()`, which shuts RTEMS down and
resets the board (QEMU with `-no-reboot` exits).

Ctrl-C and Ctrl-Z do not stop the target: on the serial console they are
ordinary characters, and RTEMS has no process to signal. In QEMU, leave with
`exit` in the IOC shell, or press Ctrl-A then x to quit QEMU itself.

## Settings (compile definitions)

| Macro | Default | Meaning |
|---|---|---|
| `PARAS_RTEMS_TASK_PRIO` | 120 | priority of every PARAS task and of `Init` (1 highest); keep below the libbsd threads |
| `PARAS_RTEMS_TASK_STACK_BYTES` | 32768 | default task stack |
| `PARAS_RTEMS_TASK_MIN_STACK_BYTES` | 32768 | floor for every task stack; socket sends through libbsd need much more stack than FreeRTOS+TCP, so smaller requests (e.g. the 8 KiB monitor sender) are raised |
| `PARAS_RTEMS_IFNAME` | `"cgem3"` | interface (QEMU zcu102: GEM3) |
| `PARAS_RTEMS_IPADDR` / `_NETMASK` / `_GATEWAY` | `192.168.100.10` / `255.255.255.0` / `192.168.100.1` | static IPv4 set-up |
| `PARAS_RTEMS_BEACON` | `"192.168.100.255"` | beacon destination |

Pass them with `RTEMS_APP_DEFINES`, e.g.
`make OS=RTEMS RTEMS_APP_DEFINES='-DPARAS_RTEMS_TASK_PRIO=110'`. If you change
`PARAS_RTEMS_TASK_PRIO`, it applies to both `rtems_init.c` and the OSAL.

The tick is 1 ms (`CONFIGURE_MICROSECONDS_PER_TICK`). Stack sizing:
`currentTaskStackHighWaterBytes()` returns 0 on RTEMS; enable
`CONFIGURE_STACK_CHECKER_ENABLED` in `rtems_init.c` and call
`rtems_stack_checker_report_usage()` instead.

## Run in QEMU (TAP qtap0 = 192.168.100.1/24 on the host)

    qemu-system-aarch64 -no-reboot -nographic -serial mon:stdio \
      -machine xlnx-zcu102 -m 4096 \
      -net nic,model=cadence_gem -net nic,model=cadence_gem \
      -net nic,model=cadence_gem \
      -net nic,model=cadence_gem,netdev=net0 \
      -netdev tap,id=net0,ifname=qtap0,script=no,downscript=no \
      -kernel build/RTEMS/PVAServerDemo

On the host:

    export EPICS_PVA_ADDR_LIST=192.168.100.255 EPICS_PVA_AUTO_ADDR_LIST=NO
    pvxlist
    pvxget <record>
