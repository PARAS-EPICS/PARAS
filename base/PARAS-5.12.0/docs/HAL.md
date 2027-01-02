# HAL and driver support

PARAS 4.10 adds two layers below the records, so a hardware driver is written
once and runs unchanged on the ZynqMP board and on a PC:

```
 records         ai ao bi bo longin longout mbbi mbbo stringin stringout waveform aao
                   |  DTYP "Driver", link "@<driver> <PARAM>"   (Driver/DevDriver.cpp)
 driver support  paras::Driver: named parameters, publish(), writes  (Driver/Driver.h)
                   |  your driver: AXI DMA, ADC, timing card ...
 HAL             paras::hal: Region, Interrupt, Event, DmaBuffer, Board  (Hal/Hal.h)
                   |
 backend         sim (OS=LINUX)              zynqmp (OS=FREERTOS BOARD=...)    
                 software device models      MMIO, GIC-400, Xil_DCache, FreeRTOS semaphores
```

The OSAL hides the operating system (tasks, mutexes, sockets); the HAL hides
the hardware platform (registers, interrupts, DMA memory). A driver uses only
the two of them.

## 1. Board files

A board file names the hardware, so a driver asks for `axidma0` and never
hard-codes an address or an interrupt number. One `[section]` per device;
keys are free-form, the HAL and the driver read the ones they need. A key
given twice in one section is an error (`key 'irq' given twice in [adcdev0]`),
not "last wins". `DeviceDesc::number()` returns false for a missing or
malformed number (`12x`, `-1`) and then leaves its output unchanged.

```ini
# examples/hal/bz10v2-axidma/board.hal
[axidma0]
compatible       = xlnx,axi-dma-7.1
regs             = 0x80000000 0x10000     # base size: Board::region("axidma0")
irq.mm2s         = 121                    # Board::interrupt("axidma0", "mm2s")
irq.s2mm         = 122
irq.priority     = 20                     # zynqmp: GIC priority 18..30
dma.length-width = 14
driver           = axidma-loopback dma0   # create driver "dma0" of this type
```

Numbers are decimal or `0x` hex; `#` and `;` start comments. Interrupt numbers
are the platform's: on the ZynqMP the GIC ID, which is the device-tree SPI
number + 32 (`interrupts = <0 89 4>` is ID 121). PL-to-PS interrupts:
`pl_ps_irq0[0..7]` = 121..128, `pl_ps_irq1[0..7]` = 136..143.

Where the board file comes from:

| how | |
|---|---|
| `paras-ioc -b board.hal ...` | framework IOC (`Ioc::loadBoard()` in your own `main`) |
| `PARAS_BOARD=board.hal` | any Linux IOC (CAPVAServerDemo ...): read when the first `DTYP "Driver"` record initializes |
| `/paras/board.hal` in the image | ZynqMP: `make ... ZYNQMP_ROOTFS_BOARD=board.hal` puts it there |

`dbior driver` in the shell prints the board (resources, interrupt counts,
region faults) and every driver's parameters.

## 2. The HAL API (`Hal/Hal.h`)

| | |
|---|---|
| `hal::Region* board().region(dev, err)` | `read32/write32/modify32(offset)`; out-of-range or unaligned accesses are dropped and counted (`faults()`) |
| `hal::Interrupt* board().interrupt(dev, line, err)` | `attach(handler, ctx)` once, `enable()`, `disable()`, `count()` |
| `hal::Event* createEvent()` | `signalFromIsr()` in the handler, `wait(timeoutMs)` in the task |
| `hal::DmaBuffer* allocDmaBuffer(bytes)` | `cpu()`, `bus()`, `syncForDevice()`, `syncForCpu()`; 64-byte aligned and sized |
| `hal::inInterrupt()` | true inside a handler |
| `hal::I2cBus* board().i2c(dev, err)` | `write(addr, data, n, err)`, `read(addr, data, n, err)`, up to 16 bytes; board key `i2c = <controller>` (ZynqMP: PS I2C0/1, polled, `i2c.hz`, default 100 kHz) |

**Interrupt handlers** (`void handler(void* ctx)`) run in interrupt context on
the ZynqMP. In a handler only: device registers through a `Region`,
`osal::Atomic` stores, `Event::signalFromIsr()`. No mutex, no allocation, no
log, no record or `Driver::set*`. Acknowledge the device's interrupt before
returning: the lines are level-triggered, an unacknowledged line fires again
at once (the sim backend disables a line that fires 100000 times in a row and
says so).

**DMA and caches.** The A53 data cache is not coherent with the PL masters
(HP ports). The rules, which `DmaBuffer` turns into calls:

1. CPU wrote the buffer, device will read it: `syncForDevice()` (clean).
2. Device will write the buffer: `syncForDevice()` too, *before* starting, so
   no dirty line is written back over the DMA data later.
3. Device wrote it, CPU will read it: `syncForCpu()` (invalidate) after the
   transfer completes and before the first read.
4. Give the device `bus()`, never `cpu()`.

The sim backend enforces all four: a buffer has a CPU copy and a device copy
and only the sync calls move data between them; bus addresses start at
`0x10000000` and the device models reject any other address with a decode
error. A driver that forgets a step fails its sim test the way it would fail
on the board.

## 3. Writing a driver (`Driver/Driver.h`)

```cpp
#include "Driver.h"

class MyAdc : public paras::Driver
{
public:
    MyAdc(const std::string& name, const paras::hal::DeviceDesc& dev) : Driver(name), device_(dev.name)
    {
        P_GAIN  = addParam("GAIN", Int32, true);      // writable: records may set it
        P_VALUE = addParam("VALUE", Float64);
        P_WAVE  = addParam("WAVE", Float64Array);
    }
    const char* typeName() const override { return "my-adc"; }

    bool start(std::string& error) override
    {
        regs_ = paras::hal::board().region(device_, error);           // "regs = ..."
        irq_  = paras::hal::board().interrupt(device_, "", error);    // "irq = ..."
        ...  // attach the handler, start a task (pva::osal::createTask)
    }

    // A record wrote GAIN: check it, program the hardware, keep the value.
    bool writeInt32(int index, int32_t value, std::string& error) override
    {
        if(index == P_GAIN && (value < 1 || value > 64)) { error = "GAIN 1..64"; return false; }
        if(index == P_GAIN) regs_->write32(GAIN_REG, value);
        return Driver::writeInt32(index, value, error);
    }

private:
    void acquisitionTask()          // woken by the interrupt's Event
    {
        for(;;) {
            event_->wait(1000);
            setFloat64(P_VALUE, ...);
            setFloat64Array(P_WAVE, ...);
            publish();             // I/O Intr records of VALUE and WAVE process once
        }
    }
    std::string device_;
    paras::hal::Region* regs_ = 0;
    paras::hal::Interrupt* irq_ = 0;
    paras::hal::Event* event_ = paras::hal::createEvent();
    int P_GAIN, P_VALUE, P_WAVE;
};

static paras::Driver* makeMyAdc(const std::string& n, const paras::hal::DeviceDesc& d, std::string& e)
{ return new MyAdc(n, d); }
// once, before the board is loaded (e.g. in your main or module init):
paras::Driver::registerType("my-adc", &makeMyAdc);
```

- `set*()` stores and time-stamps a value; `publish()` processes the
  `SCAN "I/O Intr"` records of every parameter changed since the last
  publish. Call both from tasks, never from an interrupt handler.
- `setAlarm(param, severity, "STATE", "text")` puts an alarm on a parameter;
  its records show it (severity 0 clears).
- Writes arrive in `writeInt32/writeFloat64/writeString`, and arrays from an
  `aao` record in `writeInt32Array/writeFloat64Array` (5.2.0), in the
  processing task, the record locked, the driver not locked. Return `false`
  with a text to reject: the record gets a `WRITE` alarm ("WRITE: <text>"),
  cleared by the next accepted write. Call the base class to keep the value
  (`return Driver::writeFloat64Array(index, value, error);`).

A DAC table, for example, is a writable `Float64Array` parameter:

```cpp
P_TABLE = addParam("TABLE", Float64Array, true);          // constructor

bool writeFloat64Array(int index, const std::vector<double>& v, std::string& error) override
{
    if(index != P_TABLE)
        return Driver::writeFloat64Array(index, v, error);
    if(v.empty() || v.size() > maxPoints_)
    {
        error = "TABLE needs 1.." + std::to_string(maxPoints_) + " points";
        return false;
    }
    for(std::size_t k = 0; k < v.size(); ++k)               // scale to DAC codes
        regs_->write32(reg::TABLE + 4u * k, toCode(v[k]));
    regs_->write32(reg::TABLE_LENGTH, static_cast<uint32_t>(v.size()));
    return Driver::writeFloat64Array(index, v, error);   // keep it: readback, bumpless start
}
```
- `start()` runs once after all records are initialized, in its own task
  ("DrvStart"), so it may sleep, wait for interrupts and take locks: on
  an RTOS, record initialization runs before the scheduler starts. Don't
  block in the constructor or in a factory function.

## 4. Records: DTYP "Driver"

```
record(longin, "BZ10:DMA:TRANSFERS") {
    field(DTYP, "Driver")
    field(INP,  "@dma0 TRANSFERS")
    field(SCAN, "I/O Intr")
}
```

| record | parameter type | value |
|---|---|---|
| ai | int32 / float64 | RVAL (record converts: LINR, ESLO ...) / VAL |
| ao | int32 / float64 | RVAL / VAL |
| bi, bo | int32 | 0 / non-zero |
| longin | int32, float64 | VAL |
| longout | int32 | VAL |
| mbbi, mbbo | int32 | RVAL (states by the xxVL fields) |
| stringin | any scalar | VAL as text |
| stringout | string | VAL |
| waveform (FTVL DOUBLE) | int32[] / float64[] | VAL, at most NELM elements |
| aao (FTVL DOUBLE) | writable int32[] / float64[] | VAL, at most NELM elements, to `writeInt32Array` (rounded) / `writeFloat64Array` |

Inputs take the parameter's time stamp and alarm. Outputs start from the
driver's value (bumpless) and are refused at start when the parameter is
read-only; a link to an unknown driver or parameter stops the IOC at start
with a message naming the drivers there are.

## 5. The AXI DMA (BZ10V2 design_2)

`Driver/AxiDma.h`: `axidma::Engine` drives an AXI DMA 7.1 in simple mode
(PG021) on the HAL: soft reset, run/stop, IOC and error interrupts, one
transfer per channel. The `axidma-loopback` driver tests the design's
MM2S -> `axis_data_fifo_0` -> S2MM loop:

1. fill TX with the pattern (ramp, sequence, PRBS), `syncForDevice` TX and RX;
2. arm S2MM first, then MM2S (the receiver must be ready: the FIFO is 1024
   words);
3. wait for both interrupts (`irq.*` in the board file) or poll DMASR when
   the board file has no interrupts;
4. `syncForCpu` RX, compare, count.

The driver task runs at acquisition priority (FreeRTOS 25), above the
records and the network. It blocks during every transfer (on the interrupt;
in polling mode it busy-waits at most 200 us, then polls once per ms) and
sleeps at least 1 ms per continuous period, so its CPU share is bounded by
BURST x (per-transfer CPU time) per millisecond.

Errors (DMAIntErr/SlvErr/DecErr) and timeouts reset the core and drain the
stream FIFO with one throw-away receive: the DMA reset does not reset the
FIFO in this design, and stale words would otherwise land in the next
transfer.

| parameter | | |
|---|---|---|
| LENGTH | rw | words per transfer, 1..MAX_LENGTH (4095 with a 14-bit length register) |
| PATTERN | rw | 0 ramp, 1 sequence (transfer << 16 \| index), 2 PRBS |
| START | rw | write 1: one transfer (again 1: another) |
| CONTINUOUS, PERIOD_MS, BURST | rw | repeat every PERIOD_MS, BURST transfers (1..64) each time; the task always sleeps at least 1 ms per period, also with PERIOD_MS 0, so it never starves lower-priority tasks |
| TIMEOUT_MS, WAVE_PERIOD_MS | rw | per-transfer timeout; how often TX/RX are published |
| RESET | rw | reset the core and the counters |
| TX, RX | ro | int32[] of the last transfer |
| TRANSFERS, DATA_ERRORS, TOTAL_DATA_ERRORS, DMA_ERRORS, TIMEOUTS | ro | counters (DATA_ERRORS: words wrong in the last transfer, MAJOR alarm) |
| RX_BYTES, LAST_TIME_US, MBPS | ro | S2MM length, submit-to-done time, throughput both ways |
| IRQ_MM2S, IRQ_S2MM, MM2S_SR, S2MM_SR | ro | interrupt counts, last DMASR values |
| BUSY, MODE, STATUS, MAX_LENGTH | ro | |

`examples/hal/bz10v2-axidma/` has the board file for the board, the same
board for the sim backend and `axidma.db` (macros `P`, `DRV`).

On a PC:
```sh
make OS=LINUX
cd examples/hal/bz10v2-axidma
../../../build/LINUX/paras-ioc -b board-sim.hal -m "P=BZ10:DMA:,DRV=dma0" db/axidma.db
# other terminal
paras-pvput BZ10:DMA:LENGTH 4095;  paras-pvput BZ10:DMA:START 1
paras-pvget BZ10:DMA:TRANSFERS BZ10:DMA:DATA_ERRORS BZ10:DMA:STATUS BZ10:DMA:MBPS
```

On the BZ10V2 (bitstream from `design_2_wrapper.xsa`, see
docs/FREERTOS_ZYNQMP_GUIDE.md for the platform build):
```sh
make OS=FREERTOS BOARD=QEMU \
     ZYNQMP_ROOTFS_DB=examples/hal/bz10v2-axidma/db/axidma.db \
     ZYNQMP_ROOTFS_MACROS="P=BZ10:DMA:,DRV=dma0" \
     ZYNQMP_ROOTFS_BOARD=examples/hal/bz10v2-axidma/board.hal
```
The PL must be configured before the IOC starts (FSBL with the bitstream in
BOOT.BIN, or JTAG). If it is not, the driver reports
`error: the AXI DMA does not come out of reset` instead of hanging.

Bring-up checks on the board, in order: `dbior driver` shows `regs ...
faults 0` and STATUS `idle` (the core answers on AXI-Lite); one START gives
`IRQ_MM2S` and `IRQ_S2MM` = 1 (both interrupts reach the GIC); DATA_ERRORS = 0
(cache maintenance right); then CONTINUOUS for throughput.

### The sim model

`sim.model = axi-dma-loopback` simulates the core and the FIFO at register
level: reset, RS/halted/idle, IOC/error interrupts (level, write-1-to-clear),
DMAIntErr (zero or unaligned length, packet longer than the receive buffer),
DMADecErr (address outside every DMA buffer), S2MM LENGTH = bytes received,
FIFO contents kept over a DMA reset. Keys: `sim.fifo` (words), `sim.mbps`.

Fault injection, for testing a driver's error paths: `sim.fault = <fault>[:count]`
in the board file, or `paras::axidmaSimInject(device, fault, count)` in a test.
`decerr` (address error), `corrupt` (one bit flipped), `stall` (S2MM never
accepts: timeout), `noirq` (no interrupt); `count` transfers (default 1,
0 = all).

## 5b. LLRF clocks: ZCU216 + CLK104 (`llrf-clock`)

Layers, each with its own test on the sim card (`make test-clk104`):

1. **HAL I2C**: `board().i2c("clk104", err)`, PS I2C1.
2. **Chips** (`Driver/Clk104.h`): bus switch 0x74 (channel 5), SC18IS602
   I2C-to-SPI bridge 0x2F, `Lmk04828` (SS1), `Lmx2594` ADC (SS3) and DAC
   (SS2) with lock read-back. Read-back data return on one SDO line chosen
   by a mux on an AXI GPIO in the fabric: **load the bitstream first**.
3. **Card** `clk104::Board`: `init()`, `program(lmk, lmxAdc, lmxDac)`,
   `lockStatus()`.
4. **Clock manager**, driver `llrf-clock`:
   `OFF -> PROGRAM -> LOCK -> TILES -> MTS -> NCO_SYNC -> READY`, or `FAULT`.

Plans are compiled in from `Driver/llrf_plans.h`, written by
`tools/llrf-plan` (`bench`, `rf150`, `rf325`, `rf650`). With
`CLK_SOURCE = EXT_REF_CLEAN` the RF goes into an LMK CLKin (`external_clkin`)
and the driver works out the PLL1 dividers for it (phase detector nearest to
80 kHz, as on the bench). A re-plan (`CLK_PLAN`, then `CLK_APPLY = 1`) is
accepted only in `MODE = OFF`. In READY the locks are read every
`MONITOR_MS`; loss of lock is a FAULT with a MAJOR alarm and the tiles are
shut down. A refused write (MODE other than OFF, EXT_REF_DIST on a stock
card) leaves a WRITE alarm with the reason on the output record.

```
cd examples/hal/zcu216-llrf-clock
../../../build/LINUX/paras-ioc -b board-sim.hal -m "P=CAV1:LLRF:,DRV=llrf" db/llrf-clock.db
paras-pvput CAV1:LLRF:CLK_SOURCE 1      # EXT_REF_CLEAN
paras-pvput CAV1:LLRF:CLK_PLAN 3        # rf650 (set sim.clkin1_mhz = 650 in board-sim.hal)
paras-pvput CAV1:LLRF:CLK_APPLY 1
paras-pvget CAV1:LLRF:STATE CAV1:LLRF:STATUS CAV1:LLRF:ADC_FS CAV1:LLRF:DAC_FS
```

**Not yet on the board:** the RF tiles (no RFDC/libmetal backend for FreeRTOS
yet: `rfdc = none` runs the clocks only and STATUS says so). To check on the
first board run: which GPIO bits drive the SDO mux (`mux.shift`), whether the
LMK SDO reaches the mux (`lmk.readback = no` infers the LMK lock otherwise),
and which CLKin the RF SMA reaches (`external_clkin`).

## 6. Configuration and tests

| option | |
|---|---|
| `PARAS_HAL` | board files + the target's backend |
| `PARAS_DRIVER` | `paras::Driver` and the driver registry |
| `PARAS_DRIVER_AXIDMA` | AXI DMA engine, `axidma-loopback`, its sim model |
| `PARAS_DRIVER_LLRF` | CLK104 chips and card, `llrf-clock`, the `clk104` sim model |
| `PARAS_DEVICE_<REC>_DRIVER` | DTYP "Driver" for each record type |

Targets without a backend (FreeRTOS POSIX, uC/OS-III, RTEMS) leave these out
silently; menuconfig marks them.

| test | |
|---|---|
| `make test-hal` | board parsing, regions, cache model, the engine with interrupts, the driver in interrupt and polling mode, every fault, continuous mode (also clean under ThreadSanitizer) |
| `make test-hal-ioc` | `paras-ioc` with the example over pvAccess: transfers, readbacks, waveforms, alarms, faults and recovery, a bad link |
| `make test-clk104` | CLK104 layers on the sim card: switch/bridge, each chip, read-back mux, the bench and RF plans, lock loss; then `llrf-clock`: start, rules, re-plan, fault and recovery |
| `make test-llrf-clock-ioc` | `paras-ioc` with `examples/hal/zcu216-llrf-clock` over pvAccess |
| `make check-hal` | `Hal/HalZynqMP.cpp` type-checked against the FreeRTOS/Xilinx declarations (no aarch64 compiler needed) |

All of them run in `make test` / `make check-configs` on Linux.

## 7. Driver bring-up programs (before the IOC)

The usual order: write the hardware code, prove it with a small test
program, then integrate it. A test program is a plain `main()` using the
HAL (and the driver's engine class), no records, no network. The same file
runs on the PC and on the board.

`examples/hal/bz10v2-axidma/dma_test.cpp` is the AXI DMA one: board file,
registers, reset, both interrupts, transfers of 1..4095 words with data
check, then 200 back-to-back transfers for throughput. It prints a PASS or
FAIL line per step, and a hint for the usual board problems (no bitstream,
wrong interrupt numbers, data errors from cache maintenance).

PC:
```sh
make OS=LINUX test-drvtest          # builds build/LINUX/dma_test and runs it on board-sim.hal
./build/LINUX/dma_test my-board-sim.hal   # e.g. with sim.fault = stall
```

Board: build a BOOT.BIN with the program instead of the IOC:
```sh
make OS=FREERTOS BOARD=BZ10V2 \
     ZYNQMP_TEST_SRC=examples/hal/bz10v2-axidma/dma_test.cpp \
     ZYNQMP_ROOTFS_BOARD=examples/hal/bz10v2-axidma/board.hal zynqmp-bootbin
```

| variable | default | |
|---|---|---|
| `ZYNQMP_TEST_SRC` | (none: the IOC) | your test program |
| `ZYNQMP_TEST_PRIORITY` | 25 | FreeRTOS priority of its task (1..31); 25 = a driver acquisition task in the IOC |
| `ZYNQMP_TEST_ARGS` | `/paras/board.hal` | `argv[1]` |
| `ZYNQMP_ROOTFS_BOARD` | | the board file, installed as `/paras/board.hal` |

`zynqmp-test` builds the ELF only (`build/FREERTOS_ZYNQMP_BZ10V2/drvtest`,
for JTAG). The program's `main()` runs as one FreeRTOS task, `drvtest`
(`OSAL/FreeRTOS/zynqmp/paras_test_start.cpp`); with the timer daemon
and the idle task that is the whole system: no network, no IOC tasks, output
on the UART console. When main returns, `drvtest: main returned N -> PASS/FAIL`
is printed. It links against the PARAS objects of the selected configuration
as a library, so only what the program uses is in the image.

Your own test: copy dma_test.cpp, keep `main(int argc, char** argv)` and the
board file lookup, replace the engine calls. When it passes on the board, wrap
the same calls in a `paras::Driver` (section 3) for the IOC.

## 8. Adding a backend

Implement the functions of `namespace paras::hal::backend` in `Hal/Hal<Name>.cpp`
(`createRegion`, `createInterrupt`, `allocDmaBuffer`, `createEvent`,
`inInterrupt`, `name`) and select the file in `config/components.mk`
(`PARAS_HAL_BACKEND`). Planned: Linux on the ZynqMP through UIO (registers,
interrupts) and udmabuf/dma-buf (DMA memory), so the same driver also runs
under PetaLinux.
