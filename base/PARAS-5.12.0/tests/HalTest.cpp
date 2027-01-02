// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file HalTest.cpp
 * @brief HAL, driver layer and AXI DMA tests on the sim backend (make
 *        test-hal).
 *
 * What the ZynqMP board runs is the same code: only Hal/HalZynqMP.cpp differs,
 * and `make check-hal` type-checks it against the Xilinx APIs.
 */
#include "Hal.h"
#include "HalSim.h"
#include "Driver.h"
#include "AxiDma.h"
#include "AxiDmaSim.h"
#include "OSALTask.h"
#include "OSALTime.h"

#include <cstdio>
#include <cstring>
#include <string>

namespace paras { void registerBuiltinDrivers(); }

using namespace paras;

static int g_failures = 0;
#define CHECK(cond) do { if(!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_failures; } } while(0)

static const char* kBoard =
    "# test board\n"
    "[ram0]\n"
    "regs = 0x40000000 0x100\n"
    "[axidma0]\n"
    "compatible = xlnx,axi-dma-7.1\n"
    "regs = 0x80000000 0x10000 ; AXI-Lite\n"
    "irq.mm2s = 121\n"
    "irq.s2mm = 122\n"
    "dma.length-width = 14\n"
    "sim.model = axi-dma-loopback\n"
    "driver = axidma-loopback dma0\n"
    "[axidma1]\n"
    "regs = 0x80010000 0x10000\n"
    "sim.model = axi-dma-loopback\n"
    "driver = axidma-loopback dmapoll\n"
    "[engine]\n"
    "regs = 0x80020000 0x10000\n"
    "irq.s2mm = 130\n"
    "irq.mm2s = 131\n"
    "sim.model = axi-dma-loopback\n";

/** @brief Wait until a parameter reaches at least `value`. */
static bool waitParam(Driver* d, const char* name, int32_t value, uint32_t timeoutMs = 5000)
{
    const int p = d->findParam(name);
    const uint64_t until = pva::osal::monotonicMilliseconds() + timeoutMs;
    while(pva::osal::monotonicMilliseconds() < until)
    {
        if(d->getInt32(p) >= value)
            return true;
        pva::osal::sleepMilliseconds(2);
    }
    return false;
}

/** @brief Write parameter `name` of driver `d` as a record would. */
static void put(Driver* d, const char* name, int32_t v)
{
    std::string e;
    CHECK(d->writeInt32(d->findParam(name), v, e));
}

/** @brief Checks: board. */
static void testBoard()
{
    hal::Board b;
    std::string e;
    CHECK(!b.loadText("[x\nregs = 1 2\n", "bad", e) && e.find("bad:1") == 0);
    CHECK(!b.loadText("key = 1\n", "bad", e));
    CHECK(!b.loadText("[a]\n[a]\n", "dup", e));
    CHECK(b.loadText("[a]\n regs = 0x10 0x20 # c\n irq = 7\n", "ok", e));
    const hal::DeviceDesc* a = b.device("a");
    uint64_t n = 0;
    CHECK(a != 0 && a->number("irq", n) && n == 7 && a->value("regs") == "0x10 0x20");
    CHECK(!b.loadText("[a]\n", "again", e));      // already defined
    /* A key given twice in one section is an error, not "last wins". */
    {
        hal::Board d;
        CHECK(!d.loadText("[q]\nirq = 1\nirq = 2\n", "twice", e) && e.find("twice:3") == 0 &&
              e.find("given twice") != std::string::npos);
        CHECK(d.loadText("[q]\nirq = 1\nbad = 12x\nneg = -1\n", "num", e));
        uint64_t k = 99;
        const hal::DeviceDesc* q = d.device("q");
        CHECK(q != 0 && !q->number("bad", k) && k == 99);   // left as it was on failure
        CHECK(!q->number("neg", k) && k == 99);              // "-1" is not 2^64-1
        CHECK(!q->number("none", k) && k == 99);
    }
}

/** @brief Checks: region and buffers. */
static void testRegionAndBuffers()
{
    std::string e;
    hal::Region* r = hal::board().region("ram0", e);
    CHECK(r != 0 && r == hal::board().region("ram0", e));
    r->write32(0x10, 0x12345678);
    CHECK(r->read32(0x10) == 0x12345678);
    r->modify32(0x10, 0xFF, 0x01);
    CHECK(r->read32(0x10) == 0x12345601);
    CHECK(r->faults() == 0);
    r->write32(0x100, 1);                    // outside
    r->read32(0x11);                         // unaligned
    CHECK(r->faults() == 2);
    CHECK(hal::board().region("nope", e) == 0 && !e.empty());

    /* Not coherent: the device sees CPU data only after syncForDevice. */
    hal::DmaBuffer* b = hal::allocDmaBuffer(100);
    CHECK(b != 0 && b->size() == 128 && (b->bus() & 63) == 0);
    std::memset(b->cpu(), 0x11, b->size());
    uint8_t* dev = hal::sim::deviceMemory(b->bus(), 128);
    CHECK(dev != 0 && dev[0] != 0x11);
    b->syncForDevice(0, 10);                 // whole line 0..63
    CHECK(dev[0] == 0x11 && dev[63] == 0x11 && dev[64] != 0x11);
    dev[70] = 0x22;
    CHECK(static_cast<uint8_t*>(b->cpu())[70] == 0x11);
    b->syncForCpu();
    CHECK(static_cast<uint8_t*>(b->cpu())[70] == 0x22);
    CHECK(hal::sim::deviceMemory(b->bus() + 120, 16) == 0);   // crosses the end
    CHECK(hal::sim::deviceMemory(0x1000, 4) == 0);
    delete b;
}

/** @brief The engine on its own, with interrupt handlers and events. */
struct IrqCtx
{
    axidma::Engine* engine;
    hal::Event* event;
    uint32_t sr;
};
/** @brief S2MM interrupt handler of the test. */
static void onS2mm(void* p)
{
    IrqCtx* c = static_cast<IrqCtx*>(p);
    CHECK(hal::inInterrupt());
    c->sr = c->engine->ackInterrupts(axidma::S2MM);
    c->event->signalFromIsr();
}

/** @brief Checks: engine. */
static void testEngine()
{
    std::string e;
    hal::Region* r = hal::board().region("engine", e);
    CHECK(r != 0);
    axidma::Engine engine(r, 14, 32);
    CHECK(engine.maxBytes() == 16380);
    hal::Interrupt* irq = hal::board().interrupt("engine", "s2mm", e);
    CHECK(irq != 0 && irq->number() == 130);
    hal::Event* ev = hal::createEvent();
    IrqCtx ctx = { &engine, ev, 0 };
    CHECK(irq->attach(&onS2mm, &ctx) && irq->enable());
    CHECK(!irq->attach(&onS2mm, &ctx));            // one handler per line
    CHECK(engine.reset(true));

    hal::DmaBuffer* tx = hal::allocDmaBuffer(4096);
    hal::DmaBuffer* rx = hal::allocDmaBuffer(4096);
    uint32_t* t = static_cast<uint32_t*>(tx->cpu());
    for(int k = 0; k < 1024; ++k)
        t[k] = 0xC0DE0000u + k;
    tx->syncForDevice();
    rx->syncForDevice();

    /* MM2S first, receiver later: the FIFO (1024 words) holds the packet. */
    CHECK(engine.submit(axidma::MM2S, tx->bus(), 4096));
    CHECK(hal::sim::idle(1000));
    CHECK(engine.status(axidma::MM2S) & axidma::SR_IDLE);
    CHECK(engine.submit(axidma::S2MM, rx->bus(), 4096));
    CHECK(ev->wait(1000));
    CHECK((ctx.sr & axidma::SR_IOC_IRQ) && engine.received() == 4096);
    /* Forgetting syncForCpu would leave the poison: */
    CHECK(static_cast<uint32_t*>(rx->cpu())[5] != 0xC0DE0005u);
    rx->syncForCpu();
    CHECK(std::memcmp(rx->cpu(), tx->cpu(), 4096) == 0);
    CHECK(irq->count() == 1);

    /* Packet longer than the receive buffer: DMAIntErr. */
    CHECK(engine.submit(axidma::S2MM, rx->bus(), 256));
    CHECK(engine.submit(axidma::MM2S, tx->bus(), 512));
    CHECK(ev->wait(1000));
    CHECK(ctx.sr & axidma::SR_INT_ERR);
    CHECK(engine.status(axidma::S2MM) & axidma::SR_HALTED);
    CHECK(engine.reset(true));

    /* A CPU pointer is not a bus address: DMADecErr. */
    CHECK(engine.submit(axidma::S2MM, rx->bus(), 4096));
    CHECK(engine.submit(axidma::MM2S, reinterpret_cast<uintptr_t>(tx->cpu()) & 0xFFFFFFFCu, 64));
    CHECK(hal::sim::idle(1000));
    CHECK(engine.status(axidma::MM2S) & axidma::SR_DEC_ERR);

    /* Bad lengths are refused before touching the hardware. */
    CHECK(!engine.submit(axidma::MM2S, tx->bus(), 0));
    CHECK(!engine.submit(axidma::MM2S, tx->bus(), 6));
    CHECK(!engine.submit(axidma::MM2S, tx->bus(), 16384));
    irq->disable();
    delete tx;
    delete rx;
}

/** @brief Checks: loopback driver. */
static void testLoopbackDriver(const char* name, bool interrupts)
{
    Driver* d = Driver::find(name);
    CHECK(d != 0);
    if(d == 0)
        return;
    CHECK(d->getString(d->findParam("MODE")) == (interrupts ? "interrupt" : "polling"));
    CHECK(d->getInt32(d->findParam("MAX_LENGTH")) == 4095);

    std::string e;
    CHECK(!d->writeInt32(d->findParam("LENGTH"), 4096, e) && !e.empty());
    CHECK(!d->writeInt32(d->findParam("PATTERN"), 7, e));

    put(d, "WAVE_PERIOD_MS", 0);           // TX/RX arrays after every transfer
    /* One transfer of each pattern, and the largest one. */
    int expected = 0;
    const int lengths[] = { 512, 1, 4095, 1000 };
    for(int k = 0; k < 4; ++k)
    {
        put(d, "PATTERN", k % 3);
        put(d, "LENGTH", lengths[k]);
        put(d, "START", 1);
        CHECK(waitParam(d, "TRANSFERS", ++expected));
    }
    CHECK(d->getInt32(d->findParam("TOTAL_DATA_ERRORS")) == 0);
    CHECK(d->getInt32(d->findParam("RX_BYTES")) == 4000);
    CHECK(d->getString(d->findParam("STATUS")) == "ok");
    Driver::Snapshot rx;
    CHECK(d->snapshot(d->findParam("RX"), rx) && rx.array.size() == 1000);
    if(interrupts)
    {
        CHECK(d->getInt32(d->findParam("IRQ_S2MM")) >= 4);
        CHECK(d->getInt32(d->findParam("IRQ_MM2S")) >= 4);
    }
    CHECK(d->getFloat64(d->findParam("MBPS")) > 0.0);
}

/** @brief Checks: faults. */
static void testFaults()
{
    Driver* d = Driver::find("dma0");
    put(d, "LENGTH", 256);
    int n = d->getInt32(d->findParam("TRANSFERS"));

    CHECK(axidmaSimInject("axidma0", "corrupt"));
    put(d, "START", 1);
    CHECK(waitParam(d, "TRANSFERS", ++n));
    CHECK(d->getInt32(d->findParam("DATA_ERRORS")) == 1);
    CHECK(d->getString(d->findParam("STATUS")) == "data error");
    Driver::Snapshot s;
    CHECK(d->snapshot(d->findParam("DATA_ERRORS"), s) && s.severity == 2);
    put(d, "START", 1);
    CHECK(waitParam(d, "TRANSFERS", ++n));
    CHECK(d->getInt32(d->findParam("DATA_ERRORS")) == 0);
    CHECK(d->snapshot(d->findParam("DATA_ERRORS"), s) && s.severity == 0);

    CHECK(axidmaSimInject("axidma0", "decerr"));
    put(d, "START", 1);
    CHECK(waitParam(d, "DMA_ERRORS", 1));
    CHECK(d->getString(d->findParam("STATUS")).find("DMADecErr") != std::string::npos);

    put(d, "TIMEOUT_MS", 100);
    CHECK(axidmaSimInject("axidma0", "stall"));
    put(d, "START", 1);
    CHECK(waitParam(d, "TIMEOUTS", 1));
    /* Recovered: reset plus FIFO drain, the next transfer is clean. */
    put(d, "START", 1);
    CHECK(waitParam(d, "TRANSFERS", ++n));
    CHECK(d->getInt32(d->findParam("DATA_ERRORS")) == 0);

    CHECK(axidmaSimInject("axidma0", "noirq"));
    put(d, "START", 1);
    CHECK(waitParam(d, "TIMEOUTS", 2));
    put(d, "START", 1);
    CHECK(waitParam(d, "TRANSFERS", ++n));
    CHECK(d->getInt32(d->findParam("DATA_ERRORS")) == 0);
    CHECK(!axidmaSimInject("axidma0", "bogus"));
    CHECK(!axidmaSimInject("ram0", "stall"));
}

/** @brief Checks: continuous. */
static void testContinuous()
{
    Driver* d = Driver::find("dma0");
    put(d, "RESET", 1);
    CHECK(waitParam(d, "TRANSFERS", 0));
    pva::osal::sleepMilliseconds(50);
    CHECK(d->getInt32(d->findParam("TIMEOUTS")) == 0);
    put(d, "LENGTH", 4095);
    put(d, "PERIOD_MS", 0);
    put(d, "CONTINUOUS", 1);
    CHECK(waitParam(d, "TRANSFERS", 200, 10000));
    put(d, "CONTINUOUS", 0);
    pva::osal::sleepMilliseconds(50);
    CHECK(d->getInt32(d->findParam("TOTAL_DATA_ERRORS")) == 0);

    /* The task blocks at least 1 ms per period even with PERIOD_MS 0, so
     * BURST bounds the rate (the board: lower-priority tasks keep running). */
    std::string e;
    CHECK(!d->writeInt32(d->findParam("BURST"), 0, e) && !d->writeInt32(d->findParam("BURST"), 65, e));
    put(d, "LENGTH", 16);
    const int before = d->getInt32(d->findParam("TRANSFERS"));
    put(d, "CONTINUOUS", 1);
    pva::osal::sleepMilliseconds(300);
    put(d, "CONTINUOUS", 0);
    pva::osal::sleepMilliseconds(20);
    const int oneBurst = d->getInt32(d->findParam("TRANSFERS")) - before;
    put(d, "BURST", 8);
    put(d, "CONTINUOUS", 1);
    pva::osal::sleepMilliseconds(300);
    put(d, "CONTINUOUS", 0);
    pva::osal::sleepMilliseconds(20);
    const int eightBurst = d->getInt32(d->findParam("TRANSFERS")) - before - oneBurst;
    std::printf("  PERIOD_MS 0: %d transfers in 300 ms with BURST 1, %d with BURST 8\n", oneBurst, eightBurst);
    CHECK(oneBurst > 20 && oneBurst <= 330);      // at most one per ms
    CHECK(eightBurst > oneBurst);
    put(d, "BURST", 1);
    put(d, "LENGTH", 4095);
    CHECK(d->getInt32(d->findParam("DMA_ERRORS")) == 0);
    std::printf("  continuous: %d transfers of 16 KiB, last %.1f MB/s\n", d->getInt32(d->findParam("TRANSFERS")),
                d->getFloat64(d->findParam("MBPS")));
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    registerBuiltinDrivers();
    testBoard();

    std::string e;
    CHECK(hal::board().loadText(kBoard, "test.hal", e));
    CHECK(std::string(hal::board().backend()) == "sim");
    testRegionAndBuffers();
    testEngine();

    CHECK(Driver::createFromBoard(e));
    CHECK(Driver::find("dma0") != 0 && Driver::find("dmapoll") != 0);
    CHECK(Driver::startAll(e));
    if(!e.empty())
        std::printf("  start: %s\n", e.c_str());
    testLoopbackDriver("dma0", true);
    testLoopbackDriver("dmapoll", false);
    testFaults();
    testContinuous();

    /* Unknown types and duplicate instances are reported. */
    hal::DeviceDesc none;
    CHECK(Driver::create("no-such-type", "x", none, e) == 0 && e.find("known: axidma-loopback") != std::string::npos);
    CHECK(Driver::create("axidma-loopback", "dma0", none, e) == 0);

    std::printf("%s", hal::board().report().c_str());
    if(g_failures == 0)
        std::printf("HalTest: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
