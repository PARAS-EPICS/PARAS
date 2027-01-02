<p align="center"><img src="../../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS on uC/OS-III

`OS=UCOS3` builds PARAS (PVA server, IOC, shell) on Micrium uC/OS-III. The
supported target today is the uC/OS-III **POSIX simulator** (the
`uCOS-III-Simulator` tree: kernel 3.05.01, POSIX port, uC/CPU, uC/LIB).

    make OS=UCOS3 UCOS_ROOT=/path/to/uCOS-III-Simulator
    ./build/UCOS3/PVAServerDemo tests/db/paras_all_records.db build/UCOS3/parasSupport.dbd

The simulator needs the real-time priority limit raised (`ulimit -r
unlimited`, see the simulator's README). The simulator's own `main.c` is not
used; PARAS provides `main()` in `Demo/PVAServerDemo/main.cpp`. Only
`PVAServerDemo` is built for this OS.

## Why the port looks the way it does

In the POSIX port every uC/OS-III task is a host thread, and only the task
uC/OS-III considers running is allowed to execute. A task that waits inside a
host call (`recv()`, `accept()`, `read()`, a contended `std::mutex`) is still
"running" to uC/OS-III, so lower-priority tasks never run again; this was
reproduced with a two-task test. The tick signal also interrupts such calls
with `EINTR`. Therefore:

- every wait goes through the kernel: `OSMutexPend`, `OSSemPend`,
  `OSTimeDly`;
- socket waits are a zero-timeout `poll()` followed by `OSTimeDly(1 tick)`;
  data moves with `MSG_DONTWAIT`;
- the shared log lock (`g_logMutex`) is `pva::osal::LogMutex`: `std::mutex`
  on Linux and FreeRTOS (unchanged), a kernel mutex on uC/OS-III.

## Files

| File | Uses |
|---|---|
| `OSAL/uCOS3/OSALTaskUcos.cpp` | `OSTaskCreate`; heap TCB + stack per task; the task function returns and the kernel deletes the task; memory freed later once the TCB shows `OS_TASK_STATE_DEL` twice |
| `OSAL/uCOS3/OSALMutexUcos.cpp` | `OSMutex` (nests, priority inheritance); also `LogMutex` |
| `OSAL/uCOS3/OSALEventUcos.cpp` | `OSSem`, kept binary like the FreeRTOS event |
| `OSAL/uCOS3/OSALTimerEventUcos.cpp` | `OSSem` pend with a timeout to the next deadline; same phase, overrun and stop behaviour as FreeRTOS |
| `OSAL/uCOS3/OSALTimeUcos.cpp` | time provider → clock set by `setCurrentTime()` (tick based) → simulator: host clock |
| `OSAL/uCOS3/OSALSocketUcosSim.cpp` | host BSD sockets with kernel-friendly waits; **simulator only** |
| `OSAL/uCOS3/OSALUcos.h` | internal helpers: priority, stack, tick conversion, scheduler lock |
| `Shell/Console/FreeRTOSConsole.cpp` | the console for both RTOSes (`RtosConsole`); waits with `osal::sleepMilliseconds()` |

Kernel objects are created on first use while the kernel runs, so OSAL
objects may be constructed before `OSInit()` (the database is loaded in
`main()` before `OSStart()`). Before `OSStart()` locks and waits are no-ops;
there is only one thread then.

## Start-up (Demo/PVAServerDemo/main.cpp)

`main()` registers record/device support, loads the DBD and the database,
calls `OSInit()`, creates the application task and calls `OSStart()`. The
application task:

1. calls `CPU_Init()` and `OS_CPU_SysTickInit()` (required of the first task);
2. enables round-robin scheduling (`OSSchedRoundRobinCfg`);
3. calls `paras_time_init()` (weak hook for the board clock; see
   `../../docs/TIMESTAMP.md`), warns if the clock is still unset;
4. starts the PVA server (PINI records are processed here) and the IOC shell
   task;
5. drops to `PARAS_UCOS_TASK_PRIO` and runs the server loop.

## Settings (compile definitions)

| Macro | Default | Meaning |
|---|---|---|
| `PARAS_UCOS_TASK_PRIO` | 10 | priority of every PARAS task (0 highest); must be below the kernel's tick (2), statistics (3) and timer (4) tasks |
| `PARAS_UCOS_APP_PRIO` | 5 | start-up task priority before it drops to the PARAS priority |
| `PARAS_UCOS_TASK_STACK_BYTES` | 16384 | default task stack |
| `PARAS_UCOS_APP_STACK_WORDS` | 8192 | start-up task stack (CPU_STK words) |

## Simulator settings worth changing (uCOS-III/Source)

- **Idle CPU.** The simulator burns about 98 % of a CPU when idle, PARAS or
  not (the plain hello-world `sim` does too): the port's `OSIdleTaskHook()`
  has a `sleep(1)` but the kernel only calls it when `OS_CFG_APP_HOOKS_EN` is
  1 in `os_cfg.h`. With 1, PARAS idles at about 9 %.
- **Latency.** `OS_CFG_TICK_RATE_HZ` is 100 (10 ms) in `os_cfg_app.h`. Socket
  waits poll once per tick, so each wait for data adds up to a tick, and one
  client request needs several waits: a one-shot `pvget` (search, accept,
  validation, channel create, GET init, GET) about 8 to 10, measured 101 ms
  median (m9-capture, 5.10.0); a `caget` 45 ms; a PUT plus GET about 100 ms.
  The time is per wait, not per request. 1000 Hz cuts it tenfold; a monitor
  already connected sees one tick at most.

## Validation (simulator)

- `make OS=UCOS3`: builds without errors or warnings; PARAS sources also
  clean under `-Wall -Wextra`.
- IOC: all records of `tests/db/paras_all_records.db` load; shell commands work;
  PINI records have a timestamp and evaluated alarm at start.
- PVA over TCP: PUT/GET alarm sequence on TEST:AI (1.0 LOW, −1.0 LOLO, 0.1
  LOLO held, 0.3 LOW, 5.0 NO_ALARM, 9.0 HIGH, 11.0 HIHI), every value
  timestamped; GET of TEST:NESTED with alarm and timestamp.
- Tested in a container without real-time scheduling, using
  `tools/ucos3_sim_nort_shim.c` (LD_PRELOAD, **test only**): it reports
  `RLIMIT_RTPRIO` as unlimited and keeps threads on the normal policy. Task
  switching is still done by uC/OS-III; host-level RT priority is not.
- Not yet: real `pvxget`/`pvxput`/`pvxmonitor` against this build, MONITOR
  under load, long runs.

## Real hardware

The task, mutex, event, timer and clock files use only the uC/OS-III API and
should carry over to a hardware port. The socket file does not: a board needs
a socket layer for its TCP/IP stack (for example uC/TCP-IP's BSD API), and
the console needs `paras_console_read_char()` / `paras_console_write()` for
its UART (see `Shell/README.md`).
