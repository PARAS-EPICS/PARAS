// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file AxiDma.cpp
 * @brief AXI DMA 7.1 engine and the "axidma-loopback" driver.
 *
 * See AxiDma.h.
 */
#include "AxiDma.h"

#include "Driver.h"

#include "OSALAtomic.h"
#include "OSALMutex.h"
#include "OSALTask.h"
#include "OSALTime.h"
#include "../PVA/PVALog.h"

#include <cstdio>
#include <cstring>
#include <sstream>
#include <vector>

namespace paras {
namespace axidma {

const char* statusText(uint32_t sr)
{
    if(sr & SR_DEC_ERR) return "DMADecErr (address not decoded)";
    if(sr & SR_SLV_ERR) return "DMASlvErr (slave error)";
    if(sr & SR_INT_ERR) return "DMAIntErr (length/alignment or buffer too small)";
    if(sr & SR_HALTED) return "halted";
    if(sr & SR_IDLE) return "idle";
    return "busy";
}

Engine::Engine(hal::Region* regs, uint32_t lengthWidth, uint32_t dataWidthBits)
    : regs_(regs), maxBytes_(0), align_(dataWidthBits / 8 == 0 ? 1 : dataWidthBits / 8)
{
    if(lengthWidth < 8) lengthWidth = 8;
    if(lengthWidth > 26) lengthWidth = 26;
    maxBytes_ = ((1u << lengthWidth) - 1) & ~(align_ - 1);
}

/**
 * @brief Reset the AXI DMA core (either channel's reset bit resets both) and
 *        wait for it, sleeping rather than spinning; then start both channels
 *        with their interrupts enabled or not and stale interrupt bits cleared.
 */
bool Engine::reset(bool interrupts, uint32_t timeoutUs)
{
    /* The reset bit of either channel resets the whole core. */
    regs_->write32(DMACR, CR_RESET);
    const uint64_t until = pva::osal::monotonicMicroseconds() + timeoutUs;
    while((regs_->read32(DMACR) & CR_RESET) != 0)
    {
        if(pva::osal::monotonicMicroseconds() > until)
            return false;
        pva::osal::sleepMilliseconds(1);    // block, not spin: the caller may have a high priority
    }
    const uint32_t cr = CR_RS | (interrupts ? CR_IOC_IRQ_EN | CR_ERR_IRQ_EN : 0u);
    for(int d = 0; d < 2; ++d)
    {
        const Direction dir = static_cast<Direction>(d);
        regs_->write32(base(dir) + DMASR, SR_IRQS);          // clear stale interrupt bits
        regs_->write32(base(dir) + DMACR, cr);
    }
    return (status(MM2S) & SR_HALTED) == 0 && (status(S2MM) & SR_HALTED) == 0;
}

bool Engine::submit(Direction d, uint64_t busAddress, uint32_t bytes)
{
    if(bytes == 0 || bytes > maxBytes_ || (bytes % align_) != 0 || (busAddress % align_) != 0)
        return false;
    regs_->write32(base(d) + ADDR, static_cast<uint32_t>(busAddress));
    regs_->write32(base(d) + ADDR_MSB, static_cast<uint32_t>(busAddress >> 32));
    regs_->write32(base(d) + LENGTH, bytes);                // starts the transfer
    return true;
}

uint32_t Engine::ackInterrupts(Direction d)
{
    const uint32_t sr = regs_->read32(base(d) + DMASR);
    if(sr & SR_IRQS)
        regs_->write32(base(d) + DMASR, sr & SR_IRQS);
    return sr;
}

} // namespace axidma

// ---- Driver "axidma-loopback" ----
namespace {

using pva::osal::LockGuard;
using namespace axidma;

/**
 * @brief The test data of a loopback transfer: a counting ramp, the transfer
 *        number with the word index, or a pseudo-random sequence.
 */
enum Pattern { PATTERN_RAMP = 0, PATTERN_SEQUENCE = 1, PATTERN_PRBS = 2 };

/**
 * @brief Polling mode: busy-wait at most this long before sleeping between
 *        polls.
 */
const uint64_t kPollSpinUs = 200;
/** @brief Continuous mode: transfers per wake-up (BURST) at most. */
const int32_t kMaxBurst = 64;

/**
 * @brief Driver "axidma-loopback": sends test data through an AXI DMA MM2S
 *        channel that is looped back to its S2MM channel, and checks what comes
 *        back.
 */
class AxiDmaLoopback : public Driver
{
public:
    /**
     * @brief Its parameters (LENGTH, PATTERN, START, CONTINUOUS, counters,
     *        status ...) for device `device`.
     */
    AxiDmaLoopback(const std::string& name, const hal::DeviceDesc& device)
        : Driver(name), device_(device.name), engine_(0), tx_(0), rx_(0), irqMm2s_(0), irqS2mm_(0),
          mm2sDone_(0), s2mmDone_(0), wake_(0), task_(0), lfsr_(0xACE1u), seq_(0), lastWave_(0)
    {
        P_LENGTH = addParam("LENGTH", Int32, true);
        P_PATTERN = addParam("PATTERN", Int32, true);
        P_START = addParam("START", Int32, true);
        P_CONTINUOUS = addParam("CONTINUOUS", Int32, true);
        P_PERIOD_MS = addParam("PERIOD_MS", Int32, true);
        P_BURST = addParam("BURST", Int32, true);
        P_TIMEOUT_MS = addParam("TIMEOUT_MS", Int32, true);
        P_WAVE_MS = addParam("WAVE_PERIOD_MS", Int32, true);
        P_RESET = addParam("RESET", Int32, true);
        P_TX = addParam("TX", Int32Array);
        P_RX = addParam("RX", Int32Array);
        P_TRANSFERS = addParam("TRANSFERS", Int32);
        P_DATA_ERRORS = addParam("DATA_ERRORS", Int32);
        P_TOTAL_DATA_ERRORS = addParam("TOTAL_DATA_ERRORS", Int32);
        P_DMA_ERRORS = addParam("DMA_ERRORS", Int32);
        P_TIMEOUTS = addParam("TIMEOUTS", Int32);
        P_RX_BYTES = addParam("RX_BYTES", Int32);
        P_LAST_US = addParam("LAST_TIME_US", Float64);
        P_MBPS = addParam("MBPS", Float64);
        P_IRQ_MM2S = addParam("IRQ_MM2S", Int32);
        P_IRQ_S2MM = addParam("IRQ_S2MM", Int32);
        P_MM2S_SR = addParam("MM2S_SR", Int32);
        P_S2MM_SR = addParam("S2MM_SR", Int32);
        P_BUSY = addParam("BUSY", Int32);
        P_MAX_LENGTH = addParam("MAX_LENGTH", Int32);
        P_MODE = addParam("MODE", String);
        P_STATUS = addParam("STATUS", String);

        uint64_t width = 14, data = 32;
        device.number("dma.length-width", width);
        device.number("dma.data-width", data);
        lengthWidth_ = static_cast<uint32_t>(width);
        dataWidth_ = static_cast<uint32_t>(data);
    }

    const char* typeName() const override { return "axidma-loopback"; }

    /**
     * @brief Resources and defaults; failures leave the driver in alarm, not
     *        absent.
     */
    bool init(std::string& error)
    {
        hal::Board& b = hal::board();
        hal::Region* regs = b.region(device_, error);
        if(regs == 0)
            return false;
        engine_ = new Engine(regs, lengthWidth_, dataWidth_);
        const uint32_t maxWords = engine_->maxBytes() / 4;
        tx_ = hal::allocDmaBuffer(maxWords * 4);
        rx_ = hal::allocDmaBuffer(maxWords * 4);
        mm2sDone_ = hal::createEvent();
        s2mmDone_ = hal::createEvent();
        wake_ = hal::createEvent();
        if(tx_ == 0 || rx_ == 0 || mm2sDone_ == 0 || s2mmDone_ == 0 || wake_ == 0)
        {
            error = "out of memory for DMA buffers or events";
            return false;
        }
        const hal::DeviceDesc* d = b.device(device_);
        if(d->keys.count("irq.mm2s") != 0 || d->keys.count("irq.s2mm") != 0)
        {
            irqMm2s_ = b.interrupt(device_, "mm2s", error);
            irqS2mm_ = b.interrupt(device_, "s2mm", error);
            if(irqMm2s_ == 0 || irqS2mm_ == 0)
                return false;
        }

        setInt32(P_LENGTH, maxWords < 512 ? static_cast<int32_t>(maxWords) : 512);
        setInt32(P_PATTERN, PATTERN_RAMP);
        setInt32(P_START, 0);
        setInt32(P_CONTINUOUS, 0);
        setInt32(P_PERIOD_MS, 100);
        setInt32(P_BURST, 1);
        setInt32(P_TIMEOUT_MS, 1000);
        setInt32(P_WAVE_MS, 200);
        setInt32(P_RESET, 0);
        setInt32(P_MAX_LENGTH, static_cast<int32_t>(maxWords));
        setString(P_MODE, irqMm2s_ != 0 ? "interrupt" : "polling");
        resetCounters();
        setString(P_STATUS, "not started");
        return true;
    }

    bool start(std::string& error) override
    {
        if(engine_ == 0)
        {
            error = "not initialized";
            return false;
        }
        if(irqMm2s_ != 0)
        {
            if(!irqMm2s_->attach(&AxiDmaLoopback::onMm2s, this) || !irqS2mm_->attach(&AxiDmaLoopback::onS2mm, this))
            {
                error = "cannot attach the interrupt handlers";
                return false;
            }
        }
        if(!recover("start"))
        {
            error = "the AXI DMA does not come out of reset (is the bitstream loaded?)";
            setString(P_STATUS, "error: no reset");
            setAlarm(P_STATUS, 3, "COMM", error);
            publish();
            return false;
        }
        if(irqMm2s_ != 0 && (!irqMm2s_->enable() || !irqS2mm_->enable()))
        {
            error = "cannot enable the interrupts";
            return false;
        }
        setString(P_STATUS, "idle");
        publish();
        task_ = pva::osal::createTask([this]() { loop(); }, "AxiDma", 0, pva::osal::kPriorityAcquisition);
        if(task_ == 0 || !task_->startDetached())
        {
            error = "cannot start the driver task";
            return false;
        }
        return true;
    }

    bool writeInt32(int index, int32_t value, std::string& error) override
    {
        if(index == P_LENGTH)
        {
            const int32_t max = static_cast<int32_t>(engine_ != 0 ? engine_->maxBytes() / 4 : 0);
            if(value < 1 || value > max)
            {
                error = "LENGTH must be 1.." + std::to_string(max) + " words";
                return false;
            }
        }
        else if(index == P_PATTERN && (value < 0 || value > 2))
        {
            error = "PATTERN: 0 ramp, 1 sequence, 2 PRBS";
            return false;
        }
        else if(index == P_BURST && (value < 1 || value > kMaxBurst))
        {
            error = "BURST must be 1.." + std::to_string(kMaxBurst);
            return false;
        }
        else if((index == P_PERIOD_MS || index == P_WAVE_MS) && value < 0)
        {
            error = "must be >= 0";
            return false;
        }
        else if(index == P_TIMEOUT_MS && value < 1)
        {
            error = "TIMEOUT_MS must be >= 1";
            return false;
        }
        setInt32(index, value);
        if((index == P_START || index == P_RESET || index == P_CONTINUOUS) && value != 0 && wake_ != 0)
            wake_->signal();
        return true;
    }

    std::string report() const override
    {
        std::ostringstream o;
        o << "    device " << device_ << ", " << (irqMm2s_ != 0 ? "interrupts" : "polling");
        if(irqMm2s_ != 0)
            o << " (mm2s #" << irqMm2s_->number() << " x" << irqMm2s_->count() << ", s2mm #" << irqS2mm_->number()
              << " x" << irqS2mm_->count() << ")";
        if(tx_ != 0)
        {
            char b[120];
            std::snprintf(b, sizeof b, ", tx bus 0x%llx rx bus 0x%llx", (unsigned long long)tx_->bus(),
                          (unsigned long long)rx_->bus());
            o << b;
        }
        o << "\n" << Driver::report();
        return o.str();
    }

private:
    /**
     * @brief ---- interrupt handlers (ISR context: registers, atomics, events
     *        only) ----
     */
    static void onMm2s(void* self)
    {
        AxiDmaLoopback* d = static_cast<AxiDmaLoopback*>(self);
        d->mm2sSr_.store(d->engine_->ackInterrupts(MM2S));
        d->mm2sDone_->signalFromIsr();
    }
    /**
     * @brief S2MM interrupt handler (ISR context): acknowledge the channel and
     *        wake the task.
     */
    static void onS2mm(void* self)
    {
        AxiDmaLoopback* d = static_cast<AxiDmaLoopback*>(self);
        d->s2mmSr_.store(d->engine_->ackInterrupts(S2MM));
        d->s2mmDone_->signalFromIsr();
    }

    /** @brief Set every counter parameter to 0. */
    void resetCounters()
    {
        const int counters[] = { P_TRANSFERS, P_DATA_ERRORS, P_TOTAL_DATA_ERRORS, P_DMA_ERRORS, P_TIMEOUTS,
                                 P_RX_BYTES, P_IRQ_MM2S, P_IRQ_S2MM, P_MM2S_SR, P_S2MM_SR, P_BUSY };
        for(std::size_t k = 0; k < sizeof counters / sizeof counters[0]; ++k)
            setInt32(counters[k], 0);
        setFloat64(P_LAST_US, 0.0);
        setFloat64(P_MBPS, 0.0);
    }

    /**
     * @brief Reset the core and drain what a failed transfer left in the stream
     *        FIFO (the DMA reset does not reset the FIFO): one throw-away
     *        receive.
     */
    bool recover(const char* why)
    {
        (void)why;
        if(!engine_->reset(irqMm2s_ != 0))
            return false;
        rx_->syncForDevice();
        s2mmDone_->wait(0);
        if(engine_->submit(S2MM, rx_->bus(), engine_->maxBytes()))
        {
            if(!waitDone(S2MM, 20))
                return engine_->reset(irqMm2s_ != 0);    // nothing to drain
            if(engine_->status(S2MM) & SR_ERRORS)
                return engine_->reset(irqMm2s_ != 0);
        }
        return true;
    }

    /** @brief Wait for one channel: interrupt event, or status polling. */
    bool waitDone(Direction d, uint32_t timeoutMs)
    {
        if(irqMm2s_ != 0)
            return (d == MM2S ? mm2sDone_ : s2mmDone_)->wait(timeoutMs);
        /* Spin briefly (a 16 KiB transfer takes ~50 us on the BZ10V2), then
         * poll once per millisecond: a task at acquisition priority must
         * block, or every lower-priority task (records, network) stops. */
        const uint64_t start = pva::osal::monotonicMicroseconds();
        const uint64_t until = start + static_cast<uint64_t>(timeoutMs) * 1000u;
        for(;;)
        {
            const uint32_t sr = engine_->ackInterrupts(d);
            if(sr & (SR_IDLE | SR_ERRORS | SR_HALTED))
            {
                (d == MM2S ? mm2sSr_ : s2mmSr_).store(sr);
                return true;
            }
            const uint64_t now = pva::osal::monotonicMicroseconds();
            if(now > until)
                return false;
            if(now - start > kPollSpinUs)
                pva::osal::sleepMilliseconds(1);
        }
    }

    /** @brief Word `index` of the transfer's test data for `pattern`. */
    uint32_t patternWord(int pattern, uint32_t index)
    {
        switch(pattern)
        {
        case PATTERN_SEQUENCE: return (seq_ << 16) | (index & 0xFFFFu);
        case PATTERN_PRBS:
        {
            uint32_t w = 0;
            for(int b = 0; b < 32; ++b)
            {
                const uint32_t bit = ((lfsr_ >> 0) ^ (lfsr_ >> 2) ^ (lfsr_ >> 3) ^ (lfsr_ >> 5)) & 1u;
                lfsr_ = (lfsr_ >> 1) | (bit << 15);
                w = (w << 1) | (lfsr_ & 1u);
            }
            return w;
        }
        default: return index;
        }
    }

    /** @brief One loopback transfer. */
    void transfer()
    {
        const uint32_t words = static_cast<uint32_t>(getInt32(P_LENGTH));
        const uint32_t bytes = words * 4;
        const int pattern = getInt32(P_PATTERN);
        const uint32_t timeoutMs = static_cast<uint32_t>(getInt32(P_TIMEOUT_MS));
        ++seq_;

        uint32_t* tx = static_cast<uint32_t*>(tx_->cpu());
        uint32_t* rx = static_cast<uint32_t*>(rx_->cpu());
        for(uint32_t k = 0; k < words; ++k)
        {
            tx[k] = patternWord(pattern, k);
            rx[k] = 0xDEADBEEFu;
        }
        tx_->syncForDevice(0, bytes);
        rx_->syncForDevice(0, bytes);       // no dirty RX line may be written back over the DMA data
        mm2sDone_->wait(0);
        s2mmDone_->wait(0);
        mm2sSr_.store(0);
        s2mmSr_.store(0);

        setInt32(P_BUSY, 1);
        setString(P_STATUS, "running");
        publish();

        const uint64_t t0 = pva::osal::monotonicMicroseconds();
        /* Receiver first, so the stream never backs up into the FIFO. */
        const bool submitted = engine_->submit(S2MM, rx_->bus(), bytes) && engine_->submit(MM2S, tx_->bus(), bytes);
        const bool txDone = submitted && waitDone(MM2S, timeoutMs);
        const bool rxDone = txDone && waitDone(S2MM, timeoutMs);
        const uint64_t t1 = pva::osal::monotonicMicroseconds();
        const uint32_t mm2sSr = mm2sSr_.load() != 0 ? mm2sSr_.load() : engine_->status(MM2S);
        const uint32_t s2mmSr = s2mmSr_.load() != 0 ? s2mmSr_.load() : engine_->status(S2MM);

        setInt32(P_MM2S_SR, static_cast<int32_t>(mm2sSr));
        setInt32(P_S2MM_SR, static_cast<int32_t>(s2mmSr));
        if(irqMm2s_ != 0)
        {
            setInt32(P_IRQ_MM2S, static_cast<int32_t>(irqMm2s_->count()));
            setInt32(P_IRQ_S2MM, static_cast<int32_t>(irqS2mm_->count()));
        }
        setInt32(P_BUSY, 0);

        if(!submitted)
        {
            fail(P_DMA_ERRORS, "error: transfer rejected (length or alignment)", "WRITE");
            return;
        }
        if((mm2sSr | s2mmSr) & SR_ERRORS)
        {
            const uint32_t bad = (mm2sSr & SR_ERRORS) ? mm2sSr : s2mmSr;
            fail(P_DMA_ERRORS, std::string("error: ") + ((mm2sSr & SR_ERRORS) ? "MM2S " : "S2MM ") + statusText(bad),
                 "READ");
            return;
        }
        if(!txDone || !rxDone)
        {
            fail(P_TIMEOUTS, std::string("timeout: ") + (!txDone ? "MM2S" : "S2MM") + " did not complete", "TIMEOUT");
            return;
        }

        rx_->syncForCpu(0, bytes);
        const uint32_t got = engine_->received();
        uint32_t errors = 0;
        for(uint32_t k = 0; k < words; ++k)
            if(rx[k] != tx[k])
                ++errors;
        if(got != bytes)
            errors += words;

        const double us = static_cast<double>(t1 - t0);
        setInt32(P_TRANSFERS, getInt32(P_TRANSFERS) + 1);
        setInt32(P_DATA_ERRORS, static_cast<int32_t>(errors));
        setInt32(P_TOTAL_DATA_ERRORS, getInt32(P_TOTAL_DATA_ERRORS) + static_cast<int32_t>(errors));
        setInt32(P_RX_BYTES, static_cast<int32_t>(got));
        setFloat64(P_LAST_US, us);
        setFloat64(P_MBPS, us > 0 ? 2.0 * bytes / us : 0.0);     // bytes moved both ways per us = MB/s
        setAlarm(P_DATA_ERRORS, errors != 0 ? 2 : 0, "STATE", errors != 0 ? "loopback data mismatch" : "");
        setAlarm(P_STATUS, 0, 0);
        setString(P_STATUS, errors != 0 ? "data error" : "ok");

        const uint64_t nowMs = t1 / 1000;
        const int32_t waveMs = getInt32(P_WAVE_MS);
        if(waveMs == 0 || nowMs - lastWave_ >= static_cast<uint64_t>(waveMs) || errors != 0)
        {
            lastWave_ = nowMs;
            setInt32Array(P_TX, std::vector<int32_t>(tx, tx + words));
            setInt32Array(P_RX, std::vector<int32_t>(rx, rx + words));
        }
        publish();
    }

    /**
     * @brief A transfer failed: count it in `counter`, show `status` with a
     *        MAJOR `alarm` and publish.
     */
    void fail(int counter, const std::string& status, const char* alarm)
    {
        setInt32(counter, getInt32(counter) + 1);
        setString(P_STATUS, status);
        setAlarm(P_STATUS, 2, alarm, status);
        publish();
        PVA_LOG(LogLevel::WARN, "axidma %s: %s", name().c_str(), status.c_str());
        if(!recover("error"))
        {
            setString(P_STATUS, "error: no reset after " + status);
            setAlarm(P_STATUS, 3, "COMM", "the AXI DMA does not come out of reset");
            publish();
        }
    }

    /**
     * @brief The driver task runs at acquisition priority (FreeRTOS 25 on the
     *        ZynqMP), above the scan, I/O Intr and network tasks.
     *
     * It must block regularly: in continuous mode it sleeps at least one tick
     * (1 ms) per period even with PERIOD_MS = 0, so it uses at most BURST
     * transfers' worth of CPU per millisecond and the records and clients keep
     * running. During a transfer it blocks on the interrupt (or polls once per
     * ms).
     */
    void loop()
    {
        uint64_t next = 0;
        for(;;)
        {
            const bool continuous = getInt32(P_CONTINUOUS) != 0;
            if(continuous)
            {
                const uint64_t now = pva::osal::monotonicMicroseconds() / 1000;
                if(next > now)
                    wake_->wait(static_cast<uint32_t>(next - now));
                else
                    pva::osal::sleepMilliseconds(1);      // the guaranteed gap (PERIOD_MS 0)
            }
            else
                wake_->wait(1000);

            if(getInt32(P_RESET) != 0)
            {
                setInt32(P_RESET, 0);
                resetCounters();
                setString(P_STATUS, recover("reset") ? "idle" : "error: no reset");
                publish();
            }
            const bool once = getInt32(P_START) != 0;
            const uint64_t now = pva::osal::monotonicMicroseconds() / 1000;
            if(once || (getInt32(P_CONTINUOUS) != 0 && now >= next))
            {
                if(once)
                    setInt32(P_START, 0);
                const int32_t burst = once ? 1 : getInt32(P_BURST);
                for(int32_t k = 0; k < burst; ++k)
                {
                    transfer();
                    if(getInt32(P_CONTINUOUS) == 0 || getInt32(P_RESET) != 0 || getInt32(P_START) != 0)
                        break;
                }
                next = pva::osal::monotonicMicroseconds() / 1000 + static_cast<uint32_t>(getInt32(P_PERIOD_MS));
                if(getInt32(P_CONTINUOUS) == 0)
                {
                    setString(P_STATUS, getString(P_STATUS) == "running" ? "idle" : getString(P_STATUS));
                    publish();
                }
            }
        }
    }

    std::string device_;
    uint32_t lengthWidth_, dataWidth_;
    Engine* engine_;
    hal::DmaBuffer* tx_;
    hal::DmaBuffer* rx_;
    hal::Interrupt* irqMm2s_;
    hal::Interrupt* irqS2mm_;
    hal::Event* mm2sDone_;
    hal::Event* s2mmDone_;
    hal::Event* wake_;
    pva::osal::ITask* task_;
    pva::osal::Atomic<uint32_t> mm2sSr_, s2mmSr_;
    uint32_t lfsr_, seq_;
    uint64_t lastWave_;

    int P_LENGTH, P_PATTERN, P_START, P_CONTINUOUS, P_PERIOD_MS, P_BURST, P_TIMEOUT_MS, P_WAVE_MS, P_RESET, P_TX, P_RX,
        P_TRANSFERS, P_DATA_ERRORS, P_TOTAL_DATA_ERRORS, P_DMA_ERRORS, P_TIMEOUTS, P_RX_BYTES, P_LAST_US, P_MBPS,
        P_IRQ_MM2S, P_IRQ_S2MM, P_MM2S_SR, P_S2MM_SR, P_BUSY, P_MAX_LENGTH, P_MODE, P_STATUS;
};

/**
 * @brief Factory of the "axidma-loopback" driver type.
 *
 * A driver whose init failed is kept, so its records show the problem as an
 * alarm.
 */
Driver* makeAxiDmaLoopback(const std::string& instance, const hal::DeviceDesc& device, std::string& error)
{
    AxiDmaLoopback* d = new AxiDmaLoopback(instance, device);
    if(!d->init(error))
    {
        /* Keep the driver: its records then show the problem as an alarm. */
        d->setString(d->findParam("STATUS"), "error: " + error);
        d->setAlarm(d->findParam("STATUS"), 3, "COMM", error);
        PVA_LOG(LogLevel::ERROR, "axidma %s: %s", instance.c_str(), error.c_str());
        error.clear();
    }
    return d;
}

} // namespace

void registerAxiDmaLoopback()
{
    Driver::registerType("axidma-loopback", &makeAxiDmaLoopback);
}

} // namespace paras
