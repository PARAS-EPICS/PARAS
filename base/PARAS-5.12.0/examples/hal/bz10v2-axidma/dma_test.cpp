// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file dma_test.cpp
 * @brief AXI DMA loopback bring-up test: HAL + axidma::Engine only, no IOC.
 *
 * The same file runs on a PC (HAL sim backend) and on the BZ10V2.
 *
 * PC (PARAS built for Linux, from the PARAS top directory):
 *   make OS=LINUX test-drvtest                 # builds and runs it (sim)
 *   ./build/LINUX/dma_test examples/hal/bz10v2-axidma/board-sim.hal
 *
 * Board (BOOT.BIN with this program instead of the IOC):
 *   make OS=FREERTOS FREERTOS_PORT=ZYNQMP ZYNQMP_BSP=bz10v2 \
 *        ZYNQMP_TEST_SRC=examples/hal/bz10v2-axidma/dma_test.cpp \
 *        ZYNQMP_ROOTFS_BOARD=examples/hal/bz10v2-axidma/board.hal zynqmp-bootbin
 *
 * Steps, each printed: board file -> registers -> reset -> interrupts ->
 * transfers of several lengths -> throughput. Exit code 0 = all passed.
 */
#include "Hal.h"
#include "AxiDma.h"
#include "OSALTime.h"
#ifdef PARAS_HAL_BACKEND_SIM
#include "AxiDmaSim.h"
#endif

#include <cstdio>
#include <cstring>
#include <string>

using namespace paras;

static axidma::Engine* g_dma = 0;
static hal::Event* g_mm2sDone = 0;
static hal::Event* g_s2mmDone = 0;
static volatile uint32_t g_mm2sSr = 0;
static volatile uint32_t g_s2mmSr = 0;

/** @brief Interrupt handlers: acknowledge, keep the status, wake the test. */
static void onMm2s(void*)
{
    g_mm2sSr = g_dma->ackInterrupts(axidma::MM2S);
    g_mm2sDone->signalFromIsr();
}

/** @brief S2MM interrupt handler: acknowledge and wake the test. */
static void onS2mm(void*)
{
    g_s2mmSr = g_dma->ackInterrupts(axidma::S2MM);
    g_s2mmDone->signalFromIsr();
}

/**
 * @brief Print a failed step.
 *
 * @return 1
 */
static int fail(const char* step, const std::string& why)
{
    std::printf("FAIL  %s: %s\r\n", step, why.c_str());
    return 1;
}

/**
 * @brief One loopback transfer of `words` 32-bit words; returns mismatched
 *        words or -1.
 */
static int transfer(hal::DmaBuffer* tx, hal::DmaBuffer* rx, uint32_t words, uint32_t seed, double* us)
{
    const uint32_t bytes = words * 4;
    uint32_t* t = static_cast<uint32_t*>(tx->cpu());
    uint32_t* r = static_cast<uint32_t*>(rx->cpu());
    for(uint32_t k = 0; k < words; ++k)
    {
        t[k] = (seed << 16) ^ (k * 2654435761u);
        r[k] = 0xDEADBEEFu;
    }
    tx->syncForDevice(0, bytes);          /* clean: the DMA reads TX from DDR */
    rx->syncForDevice(0, bytes);          /* no dirty RX line may overwrite the DMA data later */
    g_mm2sDone->wait(0);
    g_s2mmDone->wait(0);
    g_mm2sSr = g_s2mmSr = 0;

    const uint64_t t0 = pva::osal::monotonicMicroseconds();
    if(!g_dma->submit(axidma::S2MM, rx->bus(), bytes) || !g_dma->submit(axidma::MM2S, tx->bus(), bytes))
        return -1;
    const bool txOk = g_mm2sDone->wait(1000);
    /* An MM2S error ends the transfer: S2MM will not complete. */
    const bool rxOk = (txOk && (g_mm2sSr & axidma::SR_ERRORS) == 0) ? g_s2mmDone->wait(1000) : false;
    *us = static_cast<double>(pva::osal::monotonicMicroseconds() - t0);
    if((g_mm2sSr | g_s2mmSr) & axidma::SR_ERRORS)
    {
        std::printf("      DMA error: MM2S %s, S2MM %s\r\n", axidma::statusText(g_mm2sSr), axidma::statusText(g_s2mmSr));
        return -1;
    }
    if(!txOk || !rxOk)
    {
        std::printf("      timeout: MM2S %s (SR 0x%08x), S2MM %s (SR 0x%08x)\r\n", txOk ? "done" : "no interrupt",
                    g_dma->status(axidma::MM2S), rxOk ? "done" : "no interrupt", g_dma->status(axidma::S2MM));
        if(g_dma->status(axidma::S2MM) & axidma::SR_IDLE)
            std::printf("      the transfer finished (SR idle) but no interrupt arrived: check irq.* numbers"
                        " in the board file and the PL-PS interrupt wiring\r\n");
        return -1;
    }
    rx->syncForCpu(0, bytes);             /* invalidate before the CPU reads RX */
    int bad = 0;
    for(uint32_t k = 0; k < words; ++k)
        if(r[k] != t[k])
        {
            if(bad < 4)
                std::printf("      word %u: sent 0x%08x got 0x%08x\r\n", k, t[k], r[k]);
            ++bad;
        }
    if(g_dma->received() != bytes)
    {
        std::printf("      S2MM received %u bytes, expected %u\r\n", g_dma->received(), bytes);
        bad += static_cast<int>(words);
    }
    return bad;
}

/**
 * @brief A standalone AXI DMA loopback test through the HAL: board file and
 *        device from the command line.
 */
int main(int argc, char** argv)
{
    const char* boardFile = argc > 1 ? argv[1] : "board.hal";
    const char* device = argc > 2 ? argv[2] : "axidma0";
    std::string e;

#ifdef PARAS_HAL_BACKEND_SIM
    registerAxiDmaSimModel();
#endif
    std::printf("AXI DMA loopback test, HAL backend %s, board %s, device %s\r\n", hal::board().backend(), boardFile,
                device);

    /* 1. Board file */
    if(!hal::board().loadFile(boardFile, e))
        return fail("board file", e);
    const hal::DeviceDesc* d = hal::board().device(device);
    if(d == 0)
        return fail("board file", std::string("no [") + device + "] section");
    uint64_t lengthWidth = 14, dataWidth = 32;
    d->number("dma.length-width", lengthWidth);
    d->number("dma.data-width", dataWidth);
    std::printf("PASS  board file: %s regs = %s\r\n", device, d->value("regs").c_str());

    /* 2. Registers reachable */
    hal::Region* regs = hal::board().region(device, e);
    if(regs == 0)
        return fail("registers", e);
    g_dma = new axidma::Engine(regs, static_cast<uint32_t>(lengthWidth), static_cast<uint32_t>(dataWidth));
    std::printf("PASS  registers: MM2S DMASR 0x%08x, S2MM DMASR 0x%08x\r\n", g_dma->status(axidma::MM2S),
                g_dma->status(axidma::S2MM));

    /* 3. Interrupts */
    g_mm2sDone = hal::createEvent();
    g_s2mmDone = hal::createEvent();
    hal::Interrupt* irqTx = hal::board().interrupt(device, "mm2s", e);
    hal::Interrupt* irqRx = irqTx != 0 ? hal::board().interrupt(device, "s2mm", e) : 0;
    if(irqTx == 0 || irqRx == 0)
        return fail("interrupts", e + " (this test needs irq.mm2s and irq.s2mm)");
    if(!irqTx->attach(&onMm2s, 0) || !irqRx->attach(&onS2mm, 0))
        return fail("interrupts", "attach failed");

    /* 4. Reset and run */
    if(!g_dma->reset(true))
    {
        /* Say which part failed: the registers tell. */
        const uint32_t mcr = regs->read32(0x00), msr = regs->read32(0x04);
        const uint32_t scr = regs->read32(0x30), ssr = regs->read32(0x34);
        std::printf("      MM2S DMACR 0x%08x DMASR 0x%08x   S2MM DMACR 0x%08x DMASR 0x%08x\r\n", mcr, msr, scr, ssr);
        if(mcr == scr && msr == ssr && (mcr == 0xFFFFFFFFu || (mcr == 0 && msr == 0)))
            return fail("reset", "every register reads the same value: no AXI DMA at this address "
                                 "(wrong bitstream in BOOT.BIN, or the regs address in the board file)");
        if(mcr & axidma::CR_RESET)
            return fail("reset", "the reset bit never clears: a DMA clock is not running or the core is held "
                                 "in reset (FSBL not from this design: PL clock/reset; check the DONE LED)");
        if((mcr & axidma::CR_RS) == 0 || (scr & axidma::CR_RS) == 0)
            return fail("reset", "run/stop does not stick: the DMACR write does not reach the core");
        return fail("reset", std::string("RS is set but the core stays halted: MM2S ") + axidma::statusText(msr) +
                             ", S2MM " + axidma::statusText(ssr));
    }
    if(!irqTx->enable() || !irqRx->enable())
        return fail("interrupts", "enable failed");
    std::printf("PASS  reset: running, interrupts %u (mm2s) and %u (s2mm) enabled\r\n", irqTx->number(),
                irqRx->number());

    /* 5. Transfers */
    const uint32_t maxWords = g_dma->maxBytes() / 4;
    hal::DmaBuffer* tx = hal::allocDmaBuffer(maxWords * 4);
    hal::DmaBuffer* rx = hal::allocDmaBuffer(maxWords * 4);
    if(tx == 0 || rx == 0)
        return fail("DMA buffers", "out of memory");
    std::printf("      buffers: TX bus 0x%llx, RX bus 0x%llx, %u words max\r\n", (unsigned long long)tx->bus(),
                (unsigned long long)rx->bus(), maxWords);

    const uint32_t lengths[] = { 1, 16, 256, 1024, maxWords };
    for(std::size_t k = 0; k < sizeof lengths / sizeof lengths[0]; ++k)
    {
        double us = 0;
        const int bad = transfer(tx, rx, lengths[k], static_cast<uint32_t>(k), &us);
        if(bad != 0)
        {
            char what[64];
            std::snprintf(what, sizeof what, "transfer of %u words", lengths[k]);
            return fail(what, bad < 0 ? "see above" : std::to_string(bad) + " words wrong (data path or cache maintenance)");
        }
        std::printf("PASS  %4u words in %7.1f us\r\n", lengths[k], us);
    }
    if(irqTx->count() < 5 || irqRx->count() < 5)
        return fail("interrupt count", "handlers ran fewer times than transfers");

    /* 6. Throughput: back to back, largest transfer */
    const int repeat = 200;
    double total = 0;
    for(int k = 0; k < repeat; ++k)
    {
        double us = 0;
        if(transfer(tx, rx, maxWords, 100u + k, &us) != 0)
            return fail("throughput", "a transfer failed");
        total += us;
    }
    std::printf("PASS  %d x %u words: %.1f us each, %.1f MB/s per direction\r\n", repeat, maxWords, total / repeat,
                (maxWords * 4.0 * repeat) / total);
    std::printf("      interrupts handled: mm2s %lu, s2mm %lu\r\n", irqTx->count(), irqRx->count());
    std::printf("ALL PASSED\r\n");
    return 0;
}
