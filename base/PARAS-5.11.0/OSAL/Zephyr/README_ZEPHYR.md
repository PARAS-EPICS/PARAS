<p align="center"><img src="../../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS on Zephyr

`OSAL/Zephyr` runs PARAS (PVA server, IOC, shell) on the Zephyr RTOS with the
native kernel API (`k_thread`, `k_mutex`, `k_sem`) and Zephyr's BSD sockets.
The image is the PVAServerDemo IOC, built by Zephyr's own build system from
`Demo/PVAServerDemo/zephyr`.

Status (4.11.0): first milestone. The OSAL backend, the build integration
and the application are in place. The backend has been tested on the Linux
host against a pthread stand-in for the Zephyr kernel
(`tools/zephyr_host_shim`, `make test-zephyr-osal`). The complete image
source list, compiled as C++17 against that stand-in, runs as an IOC
(PVA get, put and monitor from a client, the IOC shell, `timeset`, `exit`).
**The first `west build` against a real Zephyr tree is still to be done**;
see "First build on Zephyr" below.

## Build and run

Needs a Zephyr workspace (`west init`, `west update`, Zephyr SDK) and the
Zephyr environment (`ZEPHYR_BASE`). Run from the PARAS root.

    # Linux process; host networking through offloaded sockets (NSOS)
    west build -b native_sim Demo/PVAServerDemo/zephyr
    ./build/zephyr/zephyr.exe            # --help lists the UART (console) options

    # Cortex-A53 in QEMU (the ZynqMP's APU), e1000 NIC on a host TAP
    west build -b qemu_cortex_a53 Demo/PVAServerDemo/zephyr
    west build -t run

    # BZ10V2 (ZynqMP A53-0, FSBL at EL3, SD card) and its QEMU twin
    west build -b bz10v2_qemu Demo/PVAServerDemo/zephyr
    $PARAS_THIRDPARTY/zephyr/scripts/run-qemu.sh
    west build -b bz10v2 Demo/PVAServerDemo/zephyr
    $PARAS_THIRDPARTY/zephyr/scripts/make-bootbin.sh          # -> build/BOOT.BIN

The BZ10V2 boards are in `paras-thirdparty/zephyr` (README there); the
application adds that folder to Zephyr's `BOARD_ROOT`.

Options (CMake cache, after `--`):

| Option | Default | Meaning |
|---|---|---|
| `PARAS_CONFIG` | `config/pva.config` | component selection, as for `make` (PVA only for now) |
| `PARAS_DB` | `tests/db/paras_all_records.db` | database embedded in the image |

    west build -b native_sim Demo/PVAServerDemo/zephyr -- \
        -DPARAS_CONFIG=config/minimal.config -DPARAS_DB=tests/db/scanner_test.db

Client side:

    # native_sim: the IOC is on the host's own ports
    export EPICS_PVA_ADDR_LIST=127.0.0.1 EPICS_PVA_AUTO_ADDR_LIST=NO
    # qemu_cortex_a53 (net-tools zeth: host 192.0.2.2, Zephyr 192.0.2.1)
    export EPICS_PVA_ADDR_LIST=192.0.2.1 EPICS_PVA_AUTO_ADDR_LIST=NO
    # bz10v2_qemu (ports forwarded by run-qemu.sh) / bz10v2 board
    export EPICS_PVA_ADDR_LIST=127.0.0.1 EPICS_PVA_AUTO_ADDR_LIST=NO
    export EPICS_PVA_ADDR_LIST=192.168.1.10 EPICS_PVA_AUTO_ADDR_LIST=NO
    pvxget TEST:AI

## Why the port looks the way it does

**Component selection stays in `config/components.mk`.** The Zephyr
`CMakeLists.txt` runs `make OS=ZEPHYR zephyr-export` at configure time. That
writes `paras_zephyr.cmake` (the selected sources), `paras_config.h` and
`parasSupport.dbd` into the Zephyr build folder. There is one component
catalog, no Kconfig copy of it to keep in step. Changing the PARAS
configuration re-runs CMake.

**No file system.** The database and the generated DBD are embedded in the
image (`generate_inc_file_for_target`) and loaded from memory
(`PVAServerDemo::loadDatabaseText`, `PARAS_loadDeviceSupportDBDText`).

**`shutdown()` across tasks is emulated.** In Zephyr `zsock_shutdown()` has
no effect. PARAS calls `ITcpSocket::shutdown()` from one task to end
another task's blocked `receive()`: PVA after a failed send, CA when
reaping a circuit. So `receive()` waits in `poll()` slices of 50 ms and
checks a shut flag between them. The receive timeout
(`setReceiveTimeoutSeconds`) is kept by the same loop and returns -1 with
`EAGAIN`, as `SO_RCVTIMEO` does on Linux (PVA's echo probe depends on it).
A send blocked in another task is bounded by the send timeout
(`CONFIG_NET_CONTEXT_SNDTIMEO`).

**Optional socket options.** `SO_REUSEADDR`, `SO_BROADCAST` and
`TCP_NODELAY` are requested; a stack without one (an offloaded stack, for
example) is reported once at INFO and is not an error.

**Task stacks are allocated at run time** (`k_thread_stack_alloc`). A
thread cannot free its own stack, so an ended task hands its context to a
small reaper thread, which joins it and frees the stack. `join()` returns
once the task's copy of the function (and everything it captured) is gone,
as on the other ports.

**The clock is calibrated, as on FreeRTOS.** `setCurrentTime()` (the shell's
`timeset`, or SNTP/RTC in the application's `paras_time_init()`) sets the
wall time; it then advances with the 64-bit cycle counter where the timer
has one, else the tick count. Before that, records keep timestamp 0. Own
clock sources register with `setTimeProvider()`.

## Files

| File | Uses |
|---|---|
| `OSALZephyr.h` | settings (Kconfig or macros), PARAS → Zephyr priority, ms → ticks |
| `OSALTaskZephyr.cpp` | `k_thread_create` on `k_thread_stack_alloc` stacks; reaper thread (`k_fifo`, `k_thread_join`, `k_thread_stack_free`) |
| `OSALMutexZephyr.cpp` | `k_mutex` (nests, priority inheritance): both mutex kinds |
| `OSALEventZephyr.cpp` | `k_sem` with limit 1; `k_sem_give` is ISR-safe |
| `OSALTimerEventZephyr.cpp` | wake-up `k_sem` taken with a timeout to the next deadline (64-bit ticks) |
| `OSALTimeZephyr.cpp` | provider → calibrated clock; `monotonic*` from `k_uptime_get` / the cycle counter |
| `OSALSocketZephyr.cpp` | BSD sockets under POSIX names, shutdown emulation, optional options |
| `../../Demo/PVAServerDemo/zephyr/` | the application: `CMakeLists.txt`, `Kconfig`, `prj.conf`, `boards/*.conf`, `src/zephyr_main.cpp` (embedded files, console hooks, MDIO PHY check, `main(void)`) |
| `paras-thirdparty/zephyr/` | boards `bz10v2` and `bz10v2_qemu`, QEMU and BOOT.BIN scripts |
| `../../tools/zephyr_host_shim/` | TEST ONLY: pthread stand-in for the kernel API, for host tests |

Shell console: `RtosConsole` (`Shell/Console/FreeRTOSConsole.cpp`) with hooks
in `zephyr_main.cpp` that poll the `zephyr,console` UART (`uart_poll_in`)
and write through `stdout` (same path and lock as `PVA_LOG`).

## Settings

Kconfig (`Demo/PVAServerDemo/zephyr/Kconfig`, e.g. in `prj.conf` or with
`west build -t menuconfig`):

| Option | Default | Meaning |
|---|---|---|
| `CONFIG_PARAS_ZEPHYR_TASK_STACK_SIZE` | 16384 | stack of a task created without a size |
| `CONFIG_PARAS_ZEPHYR_TASK_MIN_STACK_SIZE` | 12288 | floor for every PARAS task stack |
| `CONFIG_PARAS_ZEPHYR_PRIO_HIGHEST` | 2 | Zephyr priority of PARAS 99; PARAS 0 is the lowest application priority |

Macros (override with `-D`): `PARAS_ZEPHYR_TASK_PRIO` (default priority,
the middle of the range), `PARAS_ZEPHYR_PRIO_LOWEST`,
`PARAS_ZEPHYR_SOCKET_SLICE_MS` (50), `PARAS_ZEPHYR_REAPER_STACK_BYTES` (2048).

`prj.conf` sets 32 preemptible priorities (PARAS 99..0 → 2..31), a 1 ms tick
with time slicing, a 2 MiB kernel heap for task stacks and a 128 KiB main
stack (main() loads the database, as RTEMS's Init task does).

## First build on Zephyr: what to check

These depend on the Zephyr version and could not be checked without a
Zephyr tree here:

1. **Kconfig names** in `prj.conf` and `boards/*.conf`. Zephyr stops on an
   unknown symbol; remove or rename it (`CONFIG_NET_QEMU_ETHERNET` and
   `CONFIG_NET_CONTEXT_SNDTIMEO` are the most likely to have moved).
2. **POSIX socket headers** (`<sys/socket.h>`, `<poll.h>`, ...) come from
   `CONFIG_POSIX_API`. Zephyr calls that option frozen in favour of the
   POSIX option groups; if it is gone, enable the groups for sockets,
   device I/O and fd management instead (e.g. `CONFIG_POSIX_NETWORKING`,
   `CONFIG_POSIX_DEVICE_IO`, `CONFIG_POSIX_FD_MGMT`).
3. **native_sim C library.** `CONFIG_POSIX_API` with full libstdc++ selects
   Picolibc instead of the host libc; Zephyr tests that combination in CI.
4. **NSOS socket options.** If `SO_BROADCAST` is not offloaded, beacons to
   255.255.255.255 fail on native_sim; searches and connections still
   work with `EPICS_PVA_ADDR_LIST=127.0.0.1`.
5. **Stack sizes.** Enable `CONFIG_THREAD_ANALYZER` once and lower
   `CONFIG_PARAS_ZEPHYR_TASK_MIN_STACK_SIZE` / the heap to fit.
6. **File descriptors.** Each PVA client is one socket; raise the fd table
   (`CONFIG_ZVFS_OPEN_MAX` in recent Zephyr) for many clients.
7. **arm64 boards** need `CONFIG_FPU` (Zephyr otherwise compiles arm64 code
   for general registers only, and PARAS uses `double`) and a C library heap
   (`CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE`; 16 KiB by default with an MMU).
   The board files here set both; do the same for a new arm64 board.

## Next

- Channel Access on Zephyr (`CAPVAServerDemo` start-up; `zephyr-export`
  refuses `PARAS_PROTO_CA=y` until then).
- The BZ10V2 board (`paras-thirdparty/zephyr`, 4.12.0): first boot on QEMU and on
  the board, PHY address, link at 1 Gbit/s.
- SNTP in `paras_time_init()`.
