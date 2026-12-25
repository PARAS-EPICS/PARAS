<p align="center"><img src="../../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS tutorial part 3: an LLRF controller IOC

This tutorial builds the IOC for a real-world instrument: a low-level RF
(LLRF) controller for one accelerating cavity. Along the way it shows how
to write PARAS device support for hardware that:

- interrupts at a fixed frame rate (100 Hz);
- delivers large coherent data: four channels × 4096 samples per frame;
- has a register interface for setpoints and readbacks;
- has latched faults that an operator has to reset.

It runs on Linux with an in-process simulated controller, so no hardware
is needed. The device support itself touches the OS only through the OSAL,
so the same code builds into an RTOS image for a real board.

Part 1 (IrqTutorialApp in the paras-tutorials TOP) covers one interrupt
feeding one record. Part 2 (DmaTutorialApp there) covers DMA frames feeding
an ndarray. This part puts
the two together and adds priorities and latency.

## 1. Run it

```
make OS=LINUX PARAS_CONFIG=config/ca_pva.config
./build/LINUX/CAPVAServerDemo Demo/LLRFController/db/llrf_controller.db build/LINUX/parasSupport.dbd
```

In a second terminal:

```
caput LLRF:CAV01:SP:DETUNE 150          # tuner: cancel the 150 Hz microphonics
caput LLRF:CAV01:SP:PHASE_ROT 37        # cancel the -37 deg cable phase
caput LLRF:CAV01:CTRL:ENABLE 1          # closed loop
caput LLRF:CAV01:CTRL:RF_ON 1
camonitor LLRF:CAV01:RB:AMPL LLRF:CAV01:STAT:LOCKED
pvget LLRF:CAV01:ND:PICKUP              # NTNDArray, PVA
caget -# 8 LLRF:CAV01:WF:FWD            # waveform, CA and PVA
```

To see the interlock work, run the steps below. They need the commands
above to have run first: the reset in the last step only brings RF back
if the loop is closed and RF is on.

1. Trip the interlock with `caput LLRF:CAV01:SP:DETUNE -2000`.
   `STAT:INTERLOCK` goes `Tripped` (MAJOR) and RF goes off.
2. Restore the tuner with `caput LLRF:CAV01:SP:DETUNE 150`.
3. Reset with `caput LLRF:CAV01:CTRL:RESET 1`. The field comes back.

`make test-llrf` runs all of this, plus checks of the bad links, over PVA
or CA.

## 2. The layers

```
 client (CA / PVA)                          kPriorityNetwork (30)
      |
 records  ai ao bi bo longin longout waveform ndarray
      |   processed by PARASIoScanH / L     kPriorityIoScanHigh (71) / Low (59)
 device support  DevLLRF   ("LLRF")
      |   context per controller: snapshot, scan lists, LLRFAcq task (80)
 driver interface  LLRFDriver.h            registers, frames, interrupt
      |
 LLRFSimulator  (or your FPGA driver)      the "hardware"
```

Each layer does one job:

- **`LLRFDriver.h`** is the hardware contract, and it knows nothing about
  records:
  - integer registers (milli-percent, milli-degree, milliwatt);
  - one frame of four channels, as the FPGA's DMA leaves it;
  - one interrupt per frame.

  For a real board you implement this class and register it in
  `createDriver()` under a name such as `"fpga0"`. The database then uses
  `@fpga0` in place of `@sim`, and nothing else changes.
- **`LLRFSimulator`** plays the FPGA.
  - A task wakes every 10 ms. It advances a cavity model and writes the
    four waveforms. Then it calls the interrupt handler, exactly as a
    board's ISR would.
  - The model covers microphonics, fill time, closed-loop feedback with a
    power limit, reflected power, and an interlock that latches.
- **`DevLLRF`** is the device support, and it is the subject of this
  tutorial.

## 3. Writing the device support

### 3.1 One context per instrument

Many records share one controller, so `DevLLRF` creates a `Context` per
device name. The first record that names the device creates it.

```cpp
Context* contextFor(const std::string& device, std::string& error)
```

The context holds:

- the driver;
- three scan lists (`acq`, `wave`, `status`);
- the newest frame and a snapshot of the registers;
- the diagnostics;
- the acquisition task.

Each record holds only what it reads (`reg=`, `wave=` or `diag=`) and its
alarm. That per-record data is created in `createPrivateData()` and
filled from the link in `initRecord()`.

### 3.2 The link

```
field(INP, "@sim reg=AMPL_RB group=acq")
field(INP, "@sim wave=pickup group=wave")
field(OUT, "@sim reg=AMPL_SP")
```

The link is checked at load time. A bad link refuses the database with a
message that names the record and says what is wrong; the IOC never
crashes on one. The checks are:

- unknown register, channel or diagnostic;
- a write to a read-only register;
- an I/O Intr record with no `group=`;
- an ndarray with an FTVL other than SHORT.

Registers that may be written are on an allowlist in the driver
(`registerWritable`).

### 3.3 From interrupt to record: keep each stage small

```
ISR            onInterrupt()        2 atomic stores + signalFromIsr()
LLRFAcq (80)   acquisitionLoop()    copy frame + registers once, stamp time,
                                    scanIoRequest(acq / wave / status)
PARASIoScanH   records              read the snapshot, convert, post monitors
network        CA / PVA             send to clients
```

- **ISR.**
  - The handler (`onInterrupt`) runs in interrupt context on an RTOS.
    It may only store to `osal::Atomic` values and signal an event.
  - 64-bit atomics are not lock-free on a 32-bit CPU, so the sequence and
    time are stored as `uint32_t`. Differences between them stay correct
    across a wrap.
- **Acquisition task.** This is the bottom half of the interrupt.
  - It copies the frame **once**, for all twenty-odd records, into a
    scratch buffer. Then it swaps the scratch buffer with the published
    frame under a short lock.
  - Records therefore never wait on the driver, and they all see the same
    frame.
  - The task does not process records itself. It only requests the scan
    lists.
- **Records.** The IOC's I/O-scan tasks process the records, each at the
  task for the record's PRIO.
  - The acq readbacks run at PRIO HIGH.
  - The waveforms also run at PRIO HIGH, but only on every
    `WAVE_DIVIDER`-th frame (10 Hz by default).
  - The status records run at PRIO LOW, at 10 Hz.
- **Clients.** All network tasks run below the scan tasks.

### 3.4 Rates and bandwidth

At 100 Hz, four channels of 8 KB each come to 3.2 MB/s per client. That is
too much to send to every client, and nobody looks at RF waveforms at
100 Hz.

- The readback scalars update at 100 Hz.
- The waveforms update at 100/`WAVE_DIVIDER` Hz, which is 320 KB/s per
  client at the default of 10.
- Change the rate live with `caput LLRF:CAV01:DIAG:WAVE_DIVIDER 5`.

### 3.5 Raw values and scaling

Registers are integers. `ai` returns `kDeviceReadRaw` after setting
RVAL, and the record converts with `LINR "SLOPE"` and `ESLO 0.001`, as an
EPICS analog record does. An `ao` record converts in the other direction
and writes RVAL.

This keeps the engineering units in the database, where an integrator
can change them, rather than hiding them in C++.

### 3.6 Bumpless start

An IOC that restarts must not kick the cavity. Every output therefore
reads its register in `initRecord()` and starts from that value. The
record is defined (it has no UDF alarm) and carries a time stamp.

`FAULT_RESET` is a pulse register, which always reads 0. Its bo has
`HIGH 0.1`, so it returns to `Idle` by itself.

### 3.7 Time stamps

`providesTimeStamp()` returns true, which gives the records TSE -2. The
device support then stamps each record with `paras::setRecordTimeStamp`.

- Records in a group get the frame's time. That is the interrupt time
  converted to wall-clock time:

  ```
  wall = now - (monotonic_now - irq_monotonic)
  ```

  So the four waveforms and the readbacks of one frame all carry the same
  time stamp, and a client can line them up.
- All other records get the time at which they were processed.

The ndarray's `uniqueId` is the frame sequence number.

### 3.8 Alarms

`deviceAlarm()` reports the record's own alarms:

- `UDF` before the first frame;
- `COMM` when a register read fails;
- `WRITE` when a write fails.

It also clears an alarm once the condition has gone. Value alarms (HIHI
on reflected power, LOLO on detuning) are ordinary record fields in the
database.

### 3.9 Waveform or ndarray?

Both are served:

- `WF:*` waveforms (FTVL DOUBLE) can be read by every CA and PVA client:
  caget, CS-Studio, the archiver.
- `ND:*` ndarrays (FTVL SHORT) are NTNDArrays served over PVA only. They
  carry the raw int16 samples (half the bytes), the dimensions, a
  `uniqueId` and the time stamp. These are what an areaDetector-style
  viewer or a Python analysis client wants.

A CA-only image (`config/ca.config`) has no ndarray record type. To run
this database on one, delete the `ND:*` records from it.

## 4. Priorities and latency

PARAS gives every task a priority and honours PRIO (docs/PRIORITIES.md).
For this IOC the order is:

```
LLRFAcq 80 > PARASIoScanH 71 > PARASScan* > PARASIoScanL 59 > device 50 > network 30/20
```

Measure the latency with the diagnostic records:

| Record | Meaning (µs from the frame interrupt) |
|--------|----------------------------------------|
| `LAT:IRQ_TASK[_MAX]` | acquisition task running |
| `LAT:SCAN[_MAX]` | first acq record processed |
| `LAT:WAVE[_MAX]` | last waveform record processed |
| `LAT:HIST` | histogram of LAT:SCAN in 100 µs bins |
| `LAT:RESET` | clears the maxima and the histogram |
| `DIAG:FRAMES`, `DIAG:MISSED_IRQ` | frames taken; interrupts the task missed |

`dbior llrf` in the shell prints the same summary.

On Linux, start the IOC with `PARAS_LINUX_RT_PRIORITIES=1` as root (or
with `CAP_SYS_NICE`) to get SCHED_FIFO. The maxima then drop from
milliseconds to about 100 µs, unless the kernel itself is busy.

What latency to expect on stock Linux, PREEMPT_RT and an RTOS is covered
in docs/PRIORITIES.md. In short:

- **Stock Linux** is fine for simulation and supervision.
- **A real-time IOC** should run on an RTOS or PREEMPT_RT, where the time
  from interrupt to records is bounded at tens to a couple of hundred µs.
- **The RF feedback loop itself** stays in the FPGA, on every platform.

## 5. Porting to a board

1. Implement `llrf::Driver` for the FPGA, using the OSAL only:
   - registers through the bus;
   - `latestFrame()` copying from the DMA buffer that has completed;
   - the ISR calling the handler with the sequence and
     `osal::monotonicMicroseconds()`.
2. Add the driver's name to `createDriver()`.
3. Set the device name in the database, for example with
   `sed s/@sim/@fpga0/`.
4. Check that `configMAX_PRIORITIES` is at least 16 and that the network
   stack runs above `kPriorityNetwork` (docs/PRIORITIES.md).
5. Run the IOC, then read `LAT:*` and `LAT:HIST` under load.

## Files

| File | |
|------|-|
| `LLRFDriver.h` | driver interface: registers, frame, interrupt |
| `LLRFSimulator.h/.cpp` | simulated controller and cavity model |
| `DevLLRF.h/.cpp` | device support `DTYP "LLRF"` |
| `db/llrf_controller.db` | the IOC database for `LLRF:CAV01` |
| `../../tests/llrf_test.py` | `make test-llrf` |

The build options are `PARAS_DEVICE_{AI,AO,BI,BO,LONGIN,LONGOUT,WAVEFORM,NDARRAY}_LLRF`.
They are on in `config/paras.config` and off in `minimal.config`. The
NDARRAY option is off in `ca.config`, because ndarray records are
PVA-only.
