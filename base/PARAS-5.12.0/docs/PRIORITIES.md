<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# Task priorities and real-time latency

A PARAS IOC on an RTOS is a set of tasks. Their priorities decide what
happens when a frame interrupt arrives while a client is downloading a
waveform. This page covers:

- the priority scale;
- every PARAS task and its priority;
- how the scale maps onto each OS;
- the rules for an RTOS image;
- the latencies you can expect, with measured numbers.

## The scale

`osal::createTask(fn, name, stackBytes, priority)` takes a priority from
0 to 99. As in EPICS, a higher number runs first. Each port maps the
number onto its own scheme (see below). `kTaskPriorityDefault` (-1) keeps
the port's old single default.

| Constant (OSALTask.h)   | Value | For |
|-------------------------|------:|-----|
| `kPriorityAcquisition`  | 80 | the bottom half of a device interrupt (copy the frame, request scans) |
| `kPriorityIoScanHigh`   | 71 | I/O Intr records, PRIO HIGH |
| `kPriorityScanHigh`     | 70 | periodic records, PRIO HIGH |
| `kPriorityScanMedium`   | 65 | periodic records, PRIO MEDIUM |
| `kPriorityIoScanMedium` | 64 | I/O Intr records, PRIO MEDIUM |
| `kPriorityWorker`       | 64 | database links (CP/CPP, FLNK) |
| `kPriorityScanLow`      | 60 | periodic records, PRIO LOW (the default) |
| `kPriorityIoScanLow`    | 59 | I/O Intr records, PRIO LOW |
| `kPriorityDevice`       | 50 | device I/O tasks (StreamDevice ports, Modbus) |
| `kPriorityNetwork`      | 30 | CA/PVA client circuits, monitor senders |
| `kPriorityNetworkLow`   | 20 | name search (UDP), beacons, accept |

The idea behind the table:

- Records are processed before clients are served. A client that reads
  slowly therefore cannot hold up a scan; it only falls behind on updates.
- The acquisition task sits above every scan task. It only copies data
  and wakes the scan tasks, so its CPU time per frame is small and bounded.
- Device I/O sits below the scans. An asynchronous device (StreamDevice)
  does its waiting there, and its completion is then processed at the
  record's scan priority.

## PARAS tasks

| Task | Where | Priority |
|------|-------|----------|
| `PARASScan`, `PARASScanM`, `PARASScanH` | Scanner/ScannerService.cpp | ScanLow / Medium / High |
| `PARASIoScanL`, `PARASIoScanM`, `PARASIoScanH` | Scanner/IoScanService.cpp | IoScanLow / Medium / High |
| `PARASLinks` | IOC/PARASIOCLinks.cpp | Worker |
| CA circuit receive and event tasks | CA/CAServer.cpp | Network |
| CA UDP, beacon, accept | CA/CAServer.cpp | NetworkLow |
| `PVAMonitorTx`, `PVAClient` | PVA/PVAConnection.cpp, PVAUDP.cpp | Network |
| PVA `UdpRx`, `TcpAccept`, `Beacon` | PVA/PVAUDP.cpp | NetworkLow |
| StreamDevice port listener and work queue | DeviceSupport/StreamPort.cpp | Device |
| `PARASModbus` | DeviceSupport/ModbusClient.cpp | Device |
| `LLRFAcq` (tutorial) | Demo/LLRFController/DevLLRF.cpp | Acquisition |
| `LLRFSimFPGA` (simulator only) | Demo/LLRFController/LLRFSimulator.cpp | Acquisition + 5 |

The MEDIUM and HIGH tasks start only when at least one record uses that
priority. An IOC that sets no PRIO therefore has the same tasks as before.

## PRIO

```
record(ai, "CAV:AMPL") {
    field(SCAN, "I/O Intr")
    field(PRIO, "HIGH")         # LOW (default), MEDIUM, HIGH, or 0/1/2
    ...
}
```

- One scan list can hold records of different priorities. When it is
  requested, each priority's task processes its own records, highest
  first. In EPICS, `scanIoRequest` behaves the same way.
- Any other PRIO value refuses the database with an error.

## Mapping per OS

| OS | Native scheme | PARAS 0..99 maps to | Override |
|----|---------------|---------------------|----------|
| FreeRTOS | higher = first, 0 = idle | `tskIDLE_PRIORITY+1` .. `configMAX_PRIORITIES-1`, linear | `PARAS_FREERTOS_PRIORITY(p)` |
| uC/OS-III | lower = first | `PARAS_UCOS_PRIO_LOWEST` (30) .. `PARAS_UCOS_PRIO_HIGHEST` (5) | both macros |
| RTEMS | lower = first | `PARAS_RTEMS_PRIO_LOWEST` (200) .. `PARAS_RTEMS_PRIO_HIGHEST` (100) | both macros |
| Linux | SCHED_OTHER by default | SCHED_FIFO with the PARAS number, if `PARAS_LINUX_RT_PRIORITIES=1` and permitted | environment |

`osal::nativeTaskPriority(p)` returns the native value, so a BSP can print
or check it.

On Linux, SCHED_FIFO needs root or `CAP_SYS_NICE` (or an `rtprio` limit).
If the kernel refuses it, PARAS logs this once and the IOC keeps running
under normal scheduling.

## Rules for an RTOS image

1. **The network stack runs above PARAS's network tasks.**
   - lwIP's `tcpip_thread` and the Ethernet driver task must run above
     `kPriorityNetwork`, or a CA/PVA task can starve the stack it depends
     on.
   - On RTEMS, keep `PARAS_RTEMS_PRIO_*` numerically above the libbsd
     network threads; the defaults 100..200 do this.
2. **FreeRTOS: `configMAX_PRIORITIES` must be at least 16.**
   - With fewer levels, distinct PARAS levels collapse onto the same
     native level.
   - The scan levels must stay distinct, or PRIO HIGH means nothing.
   - Check this with `nativeTaskPriority()`, or define
     `PARAS_FREERTOS_PRIORITY`.
3. **Interrupt handlers may only:**
   - store to an `osal::Atomic` (lock-free, at most pointer size);
   - call `IEvent::signalFromIsr()`.

   They may not copy frames, lock mutexes or process records. That work
   belongs to an acquisition task (DevLLRF.cpp shows the pattern). The ISR
   priority must also be set so that FreeRTOS API calls are allowed
   (`configMAX_SYSCALL_INTERRUPT_PRIORITY`).
4. **Keep the hard loop out of the IOC.**
   - A feedback loop that needs microseconds belongs in the FPGA or in a
     dedicated core or ISR.
   - The IOC's job is supervision, setpoints and data: milliseconds, with
     bounded latency.
5. **Size the stacks.**
   - A task's priority does not help if its stack overflows.
   - Use the stack-check hooks of the RTOS during commissioning.

## What latency to expect

The latency measured here is the time from the frame interrupt until the
records have processed.

| Platform | interrupt → task | interrupt → records | Tail (worst case) | Notes |
|----------|-----------------:|--------------------:|------------------:|-------|
| Linux, normal scheduling | 50–500 µs | 0.1–1 ms | > 10 ms | No guarantee. Fine for a simulation or a slow-control IOC. |
| Linux, `PARAS_LINUX_RT_PRIORITIES=1` | 20–100 µs | 50–300 µs | 1–5 ms | SCHED_FIFO without a real-time kernel. Tails come from the kernel. |
| Linux PREEMPT_RT + SCHED_FIFO | 10–50 µs | 50–200 µs | < 300 µs | Isolate a core (`isolcpus`) for the best tails. |
| FreeRTOS, Zynq-7000 A9 at 667 MHz | 1–5 µs | 30–150 µs | bounded by the higher-priority work | Deterministic. Record processing time dominates. |
| RTEMS / uC/OS-III, similar CPU | 2–10 µs | 30–200 µs | bounded | as FreeRTOS |

The figures for the RTOS rows and PREEMPT_RT are typical published values
for these platforms and records of this size. They are not measurements
on PARAS hardware. Measure your own board with the LLRF tutorial's
latency records (below).

What happens after the records is not real-time on any platform. The CA
or PVA update reaches a client after network and client delays. Sending
32 KB of waveform takes about 3 ms at 100 Mbit/s and 0.3 ms at 1 Gbit/s.
A monitor never delays a scan: it only falls behind.

### Measured: the LLRF tutorial on Linux

These numbers come from `make test-llrf`, with the simulator at 100
frames/s and 4 × 4096 samples. They were measured on a shared cloud VM
under normal scheduling, while the test's clients were also running. The
values are in µs, shown as last / maximum.

| Stage | PVA run | CA run |
|-------|--------:|-------:|
| interrupt → acquisition task | 370 / 2091 | 85 / 1627 |
| interrupt → first record of the frame | 118 / 2457 | 179 / 2216 |
| interrupt → last waveform of the frame | 384 / 1440 | 417 / 1887 |
| missed interrupts | 0 | 0 |

Typical values are a few hundred µs. The tails of 2 ms are what normal
Linux scheduling allows. An earlier run in a busier VM reached a maximum
of 24 ms and missed 2 interrupts, which shows why a real IOC needs an
RTOS or PREEMPT_RT.

To measure your own system, use these records:

- `LLRF:CAV01:LAT:*` for the last and maximum values;
- `LAT:HIST`, a histogram in 100 µs bins;
- `LAT:RESET` to clear them;
- `dbior llrf` in the shell for a summary.
