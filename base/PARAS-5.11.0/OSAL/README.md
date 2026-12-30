<p align="center"><img src="../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# OSAL — operating system abstraction layer

Everything above this layer (PVA protocol, IOC, records, shell) uses only the
public headers in this folder. Each supported OS has its own folder with the
implementation; exactly one is built (`make OS=...`).

```
OSAL/                public API and OS-independent code
  OSALConfig.h         OS selection (OSAL_TARGET_OS, OSAL_IS_*)
  OSALTask.h           tasks, sleepMilliseconds(), stack high-water mark
  OSALMutex.h          mutex, recursive mutex, tryLock(), LockGuard
  OSALWorkQueue.h      bounded work queue (portable: built on task, event, mutex)
  OSALEvent.h          binary event (signal / signalFromIsr / wait)
  OSALTimerEvent.h     periodic and one-shot timer event
  OSALTime.h           wall clock, time provider, setCurrentTime(), monotonicMilliseconds()
  OSALSocket.h         TCP and UDP sockets; receiveFor() (ms timeout, same result on every OS)
  OSALLogMutex.h       lock for log and console output (g_logMutex, LogGuard): an OSAL mutex on every OS
  OSALAtomic.h         Atomic<T>: lock-free flags, counters, pointers (refuses types needing a lock)
  PVALogGlobals.cpp    log level and log lock
  README_TimerEvent.md

  Linux/               make OS=LINUX     (pthreads, BSD sockets)
  FreeRTOS/            make OS=FREERTOS  (FreeRTOS + FreeRTOS+TCP) — README_FreeRTOS.md
  uCOS3/               make OS=UCOS3     (uC/OS-III; sockets for the POSIX simulator) — README_UCOS3.md
  RTEMS/               make OS=RTEMS     (RTEMS Classic API; libbsd sockets via Linux/OSALSocketLinux.cpp) — README_RTEMS.md
  Zephyr/              west build Demo/PVAServerDemo/zephyr  (Zephyr kernel API, Zephyr BSD sockets;
                       make OS=ZEPHYR zephyr-export gives it the component selection) — README_ZEPHYR.md
```

File names keep the OS suffix (`OSALTaskLinux.cpp`, `OSALTaskFreeRTOS.cpp`,
...) so that build systems that put all objects in one directory, such as
Vitis managed builds, never see two files with the same name.

## Adding an OS

1. Add `OSAL_OS_<NAME>` and `OSAL_IS_<NAME>` to `OSALConfig.h`.
2. Create `OSAL/<Name>/` with one implementation of each header: task,
   mutex, event, timer event, time, socket; plus `LogMutex` if `std::mutex`
   is not usable there (see `uCOS3/OSALMutexUcos.cpp`).
3. Add an `ifeq ($(OS),<NAME>)` block to the Makefile listing those files.
4. Add start-up code to `Demo/PVAServerDemo/main.cpp`.

## Vitis

Add the folder for the target OS (e.g. `OSAL/FreeRTOS/`) and the OS-independent
files in `OSAL/` to the project; leave the other OS folders out. The include
path needs `OSAL/` and, for FreeRTOS, `OSAL/FreeRTOS/` (for
`FreeRTOSNetworkSupport.h`).
