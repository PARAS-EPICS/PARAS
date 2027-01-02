// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file LlrfAcq.cpp
 * @brief Driver "llrf-acq": see LlrfAcq.h.
 */
#include "LlrfAcq.h"

#include "LlrfDsp.h"
#include "LlrfRegs.h"

#include "AxiDma.h"
#include "Driver.h"
#include "Hal.h"
#include "OSALAtomic.h"
#include "OSALTask.h"
#include "OSALTime.h"
#include "PVALog.h"

#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

namespace llrf {
namespace {

using paras::Driver;
namespace hal = paras::hal;
/**
 * @brief paras::axidma drives a Xilinx AXI DMA engine (registers, start a
 *        transfer, read its status) on top of a HAL Region: one implementation
 *        for every board that has the IP.
 */
namespace axidma = paras::axidma;

/**
 * @brief How long the task waits for a pulse before it reports "no trigger".
 */
const uint32_t kTriggerTimeoutMs = 1000;

/**
 * @brief Driver "llrf-acq" (tutorial): arms the LLRF core, takes each pulse
 *        through the AXI DMA and turns it into waveforms and amplitude/phase
 *        results.
 */
class LlrfAcq : public Driver
{
public:
    // ---- Step 4: parameters ----
    /**
     * @brief Its parameters (settings, results, counters) for device `device`
     *        and the DMA device named in its `dma` key.
     */
    LlrfAcq(const std::string& name, const hal::DeviceDesc& device)
        : Driver(name), device_(device.name), dmaDevice_(device.value("dma"))
    {
        // settings: written by output records (true = writable)
        P_RUN        = addParam("RUN", Int32, true);
        P_SAMPLES    = addParam("SAMPLES", Int32, true);
        P_TRIG_US    = addParam("TRIG_PERIOD_US", Int32, true);
        P_AMP_SP     = addParam("AMP_SP", Float64, true);
        P_PHASE_SP   = addParam("PHASE_SP", Float64, true);
        P_AMP_CAL    = addParam("AMP_CAL", Float64, true);
        P_WIN_START  = addParam("WIN_START", Int32, true);
        P_WIN_LEN    = addParam("WIN_LEN", Int32, true);
        P_WAVE_MS    = addParam("WAVE_PERIOD_MS", Int32, true);
        P_TIMEOUT_MS = addParam("TIMEOUT_MS", Int32, true);
        P_RESET      = addParam("RESET_COUNTERS", Int32, true);
        // results: read by input records (SCAN "I/O Intr")
        P_AMP        = addParam("AMP", Float64Array);
        P_PHASE      = addParam("PHASE", Float64Array);
        P_AMP_AVG    = addParam("AMP_AVG", Float64);
        P_AMP_RMS    = addParam("AMP_RMS", Float64);
        P_PHASE_AVG  = addParam("PHASE_AVG", Float64);
        P_PHASE_RMS  = addParam("PHASE_RMS", Float64);
        // diagnostics
        P_PULSES     = addParam("PULSES", Int32);
        P_FPGA_CNT   = addParam("FPGA_PULSE_CNT", Int32);
        P_MISSED     = addParam("MISSED", Int32);
        P_DMA_ERRORS = addParam("DMA_ERRORS", Int32);
        P_TIMEOUTS   = addParam("TIMEOUTS", Int32);
        P_DMA_US     = addParam("DMA_US", Float64);
        P_PROC_US    = addParam("PROC_US", Float64);
        P_IRQ_PULSE  = addParam("IRQ_PULSE", Int32);
        P_IRQ_DMA    = addParam("IRQ_DMA", Int32);
        P_STATUS     = addParam("STATUS", String);

        uint64_t width = 14, data = 32;
        if(const hal::DeviceDesc* d = hal::board().device(dmaDevice_))
        {
            d->number("dma.length-width", width);
            d->number("dma.data-width", data);
        }
        lengthWidth_ = static_cast<uint32_t>(width);
        dataWidth_ = static_cast<uint32_t>(data);

        // defaults: the output records start from these (bumpless)
        setInt32(P_RUN, 1);
        setInt32(P_SAMPLES, 2048);
        setInt32(P_TRIG_US, 100000);          // 10 Hz internal trigger
        setFloat64(P_AMP_CAL, 10.0);          // MV at full scale (calibrate!)
        setFloat64(P_AMP_SP, 6.0);
        setFloat64(P_PHASE_SP, 30.0);
        setInt32(P_WIN_START, 700);
        setInt32(P_WIN_LEN, 600);
        setInt32(P_WAVE_MS, 200);             // waveforms at most 5 per second
        setInt32(P_TIMEOUT_MS, 100);
        setInt32(P_RESET, 0);
        resetCounters();
        setString(P_STATUS, "not started");
    }

    const char* typeName() const override { return "llrf-acq"; }

    /* ---- Step 5: resources and the task --------------------------------- */
    /**
     * @brief Board resources: regions, interrupts, DMA buffer, events.
     *
     * Called by the factory; a failure leaves the driver in alarm, not absent.
     */
    bool init(std::string& error)
    {
        hal::Board& b = hal::board();
        if(dmaDevice_.empty())
        {
            error = device_ + ": no \"dma = <device>\" key";
            return false;
        }
        core_ = b.region(device_, error);
        hal::Region* dmaRegs = b.region(dmaDevice_, error);
        if(core_ == 0 || dmaRegs == 0)
            return false;
        engine_ = new axidma::Engine(dmaRegs, lengthWidth_, dataWidth_);
        irqPulse_ = b.interrupt(device_, "pulse", error);
        irqDma_ = b.interrupt(dmaDevice_, "s2mm", error);
        if(irqPulse_ == 0 || irqDma_ == 0)
            return false;

        maxSamples_ = engine_->maxBytes() / 4;
        if(maxSamples_ > MAX_SAMPLES)
            maxSamples_ = MAX_SAMPLES;
        // A DMA buffer is memory the DMA engine can write: physically contiguous,
        // with an address on the bus (bus()) for the engine and one for the CPU
        // (cpu()). It is allocated once, here, for the largest pulse.
        buffer_ = hal::allocDmaBuffer(maxSamples_ * 4);
        pulseEvent_ = hal::createEvent();
        dmaEvent_ = hal::createEvent();
        if(buffer_ == 0 || pulseEvent_ == 0 || dmaEvent_ == 0)
        {
            error = "out of memory for the DMA buffer or events";
            return false;
        }
        return true;
    }

    /* After every record is initialized (Driver::startAllDeferred). */
    /**
     * @brief Order matters: check the FPGA is there (ID register), attach the
     *        handlers, reset the DMA, clear stale status, and only then enable
     *        the interrupts, so no interrupt arrives before everything is
     *        ready.
     */
    bool start(std::string& error) override
    {
        if(engine_ == 0)
        {
            error = "not initialized";
            return false;
        }
        const uint32_t id = core_->read32(REG_ID);
        if(id != ID_VALUE)
        {
            char b[96];
            std::snprintf(b, sizeof b, "LLRF core ID 0x%08x, expected 0x%08x (bitstream loaded?)", id, ID_VALUE);
            error = b;
            setString(P_STATUS, "error: no LLRF core");
            setAlarm(P_STATUS, 3, "COMM", error);
            publish();
            return false;
        }
        if(!irqPulse_->attach(&LlrfAcq::onPulse, this) || !irqDma_->attach(&LlrfAcq::onDma, this))
        {
            error = "cannot attach the interrupt handlers";
            return false;
        }
        if(!engine_->reset(true))
        {
            error = "the AXI DMA does not come out of reset";
            setString(P_STATUS, "error: DMA reset");
            setAlarm(P_STATUS, 3, "COMM", error);
            publish();
            return false;
        }
        core_->write32(REG_STATUS, ST_PULSE | ST_OVERFLOW);     // nothing stale
        if(!irqPulse_->enable() || !irqDma_->enable())
        {
            error = "cannot enable the interrupts";
            return false;
        }
        applySettings();                                        // registers from the parameters
        setString(P_STATUS, getInt32(P_RUN) ? "waiting for trigger" : "stopped");
        publish();

        task_ = pva::osal::createTask([this]() { loop(); }, "LlrfAcq", 0, pva::osal::kPriorityAcquisition);
        if(task_ == 0 || !task_->startDetached())
        {
            error = "cannot start the acquisition task";
            return false;
        }
        return true;
    }

    // ---- Step 9: writes from records ----
    bool writeInt32(int index, int32_t value, std::string& error) override
    {
        if(index == P_SAMPLES && (value < 16 || value > static_cast<int32_t>(maxSamples_)))
        {
            error = "SAMPLES must be 16.." + std::to_string(maxSamples_);
            return false;
        }
        if((index == P_TRIG_US && value < 1000) || ((index == P_WAVE_MS || index == P_WIN_START) && value < 0) ||
           ((index == P_WIN_LEN || index == P_TIMEOUT_MS) && value < 1))
        {
            error = "value out of range";
            return false;
        }
        setInt32(index, value);
        if(core_ == 0)
            return true;                     // no hardware: kept for start()
        if(index == P_RUN)
        {
            core_->write32(REG_CTRL, value ? CTRL_RUN | CTRL_IRQ_EN : 0u);
            setString(P_STATUS, value ? "waiting for trigger" : "stopped");
            setAlarm(P_STATUS, 0, 0);
        }
        else if(index == P_SAMPLES)
            core_->write32(REG_SAMPLES, static_cast<uint32_t>(value));
        else if(index == P_TRIG_US)
            core_->write32(REG_TRIG_PERIOD, static_cast<uint32_t>(value));
        else if(index == P_RESET && value != 0)
        {
            resetCounters();
            setInt32(P_RESET, 0);
        }
        return true;
    }

    bool writeFloat64(int index, double value, std::string& error) override
    {
        if(index == P_AMP_CAL && !(value > 0))
        {
            error = "AMP_CAL must be > 0";
            return false;
        }
        if(index == P_AMP_SP && (value < 0 || value > getFloat64(P_AMP_CAL)))
        {
            std::ostringstream o;
            o << "AMP_SP must be 0.." << getFloat64(P_AMP_CAL) << " (AMP_CAL)";
            error = o.str();
            return false;
        }
        setFloat64(index, value);
        if(core_ != 0 && (index == P_AMP_SP || index == P_PHASE_SP || index == P_AMP_CAL))
            writeSetpoints();
        return true;
    }

    std::string report() const override
    {
        std::ostringstream o;
        o << "    core " << device_ << ", dma " << dmaDevice_;
        if(irqPulse_ != 0)
            o << " (pulse #" << irqPulse_->number() << " x" << irqPulse_->count() << ", s2mm #" << irqDma_->number()
              << " x" << irqDma_->count() << ")";
        o << ", max " << maxSamples_ << " samples\n" << Driver::report();
        return o.str();
    }

private:
    /* ---- Step 6: interrupt handlers --------------------------------------
     * Interrupt context: registers, atomics and events only. No processing,
     * no allocation, no locks, no logging, no set*()/publish(). */
    /**
     * @brief Read STATUS, write the same bits back to clear them (write 1 to
     *        clear), keep them for the task (atomic), and wake it.
     */
    static void onPulse(void* self)
    {
        LlrfAcq* d = static_cast<LlrfAcq*>(self);
        const uint32_t st = d->core_->read32(REG_STATUS);
        d->core_->write32(REG_STATUS, st);         // write 1 to clear: the line drops
        d->pulseStatus_.store(st);
        d->pulseEvent_->signalFromIsr();
    }
    /**
     * @brief DMA interrupt handler (ISR context): acknowledge the S2MM channel
     *        and wake the acquisition task.
     */
    static void onDma(void* self)
    {
        LlrfAcq* d = static_cast<LlrfAcq*>(self);
        d->dmaStatus_.store(d->engine_->ackInterrupts(axidma::S2MM));
        d->dmaEvent_->signalFromIsr();
    }

    // ---- Step 7: the acquisition task ----
    /**
     * @brief Runs at kPriorityAcquisition, above the scan, I/O Intr and network
     *        tasks: it must block (on the events) and never spin.
     */
    void loop()
    {
        for(;;)
        {
            if(!pulseEvent_->wait(kTriggerTimeoutMs))
            {
                if(getInt32(P_RUN) != 0)
                {
                    setString(P_STATUS, "no trigger");
                    setAlarm(P_STATUS, 1, "TIMEOUT", "no pulse for 1 s");
                }
                publish();
                continue;
            }
            acquire();
        }
    }

    /**
     * @brief One pulse: read the core's counters, move the samples by DMA,
     *        check the transfer, compute amplitude and phase, publish.
     *
     * Any error goes through fail(), which counts it, raises an alarm and
     * resets the DMA.
     */
    void acquire()
    {
        const uint32_t st = pulseStatus_.exchange(0);
        const uint32_t count = core_->read32(REG_PULSE_CNT);
        const uint32_t samples = core_->read32(REG_PULSE_SAMPLES);

        // pulses the FPGA saw but we did not get (FIFO full, or we were late)
        if(haveLast_ && count - lastCount_ > 1)
            setInt32(P_MISSED, getInt32(P_MISSED) + static_cast<int32_t>(count - lastCount_ - 1));
        haveLast_ = true;
        lastCount_ = count;
        setInt32(P_FPGA_CNT, static_cast<int32_t>(count));
        setInt32(P_IRQ_PULSE, static_cast<int32_t>(irqPulse_->count()));
        if(!(st & ST_PULSE))
            return;                                  // overflow only: nothing in the FIFO
        if(samples == 0 || samples > maxSamples_)
        {
            fail(P_DMA_ERRORS, "error: pulse of " + std::to_string(samples) + " samples", "READ");
            return;
        }

        // DMA: one S2MM transfer moves the pulse from the FIFO into memory
        const uint32_t bytes = samples * 4;
        // Cache coherence, step 1: the CPU caches memory. Before the DMA writes,
        // flush the cache for the buffer, so a dirty cache line is not written
        // back later on top of the new data.
        buffer_->syncForDevice(0, bytes);           // no dirty cache line may land on the DMA data
        dmaEvent_->wait(0);                          // drop a stale signal
        dmaStatus_.store(0);
        const uint64_t t0 = pva::osal::monotonicMicroseconds();
        if(!engine_->submit(axidma::S2MM, buffer_->bus(), bytes))
        {
            fail(P_DMA_ERRORS, "error: transfer rejected (length or alignment)", "WRITE");
            return;
        }
        const bool done = dmaEvent_->wait(static_cast<uint32_t>(getInt32(P_TIMEOUT_MS)));
        const uint64_t t1 = pva::osal::monotonicMicroseconds();
        const uint32_t sr = dmaStatus_.load() != 0 ? dmaStatus_.load() : engine_->status(axidma::S2MM);
        setInt32(P_IRQ_DMA, static_cast<int32_t>(irqDma_->count()));
        if(sr & axidma::SR_ERRORS)
        {
            fail(P_DMA_ERRORS, std::string("error: S2MM ") + axidma::statusText(sr), "READ");
            return;
        }
        if(!done)
        {
            fail(P_TIMEOUTS, "timeout: S2MM did not complete", "TIMEOUT");
            return;
        }
        // Cache coherence, step 2: after the DMA wrote, invalidate the cache for
        // the buffer, so the CPU reads the new data from memory, not old copies.
        buffer_->syncForCpu(0, bytes);               // invalidate: read what the DMA wrote
        const uint32_t got = engine_->received();
        if(got != bytes)
        {
            fail(P_DMA_ERRORS, "error: received " + std::to_string(got) + " of " + std::to_string(bytes) + " bytes",
                 "READ");
            return;
        }

        // ---- Step 8: processing (LlrfDsp.cpp) ----
        iqToAmplitudePhase(static_cast<const uint32_t*>(buffer_->cpu()), samples, getFloat64(P_AMP_CAL), amp_,
                           phase_);
        const FlatTop ft = flatTop(amp_, phase_, static_cast<std::size_t>(getInt32(P_WIN_START)),
                                   static_cast<std::size_t>(getInt32(P_WIN_LEN)));
        const uint64_t t2 = pva::osal::monotonicMicroseconds();

        // ---- results to parameters; publish() runs the I/O Intr records ----
        setInt32(P_PULSES, getInt32(P_PULSES) + 1);
        setFloat64(P_DMA_US, static_cast<double>(t1 - t0));
        setFloat64(P_PROC_US, static_cast<double>(t2 - t1));
        setFloat64(P_AMP_AVG, ft.amplitude);
        setFloat64(P_AMP_RMS, ft.amplitudeRms);
        setFloat64(P_PHASE_AVG, ft.phaseDeg);
        setFloat64(P_PHASE_RMS, ft.phaseRmsDeg);
        if(ft.samples == 0)
            setAlarm(P_AMP_AVG, 1, "CALC", "flat-top window outside the pulse");
        else
            setAlarm(P_AMP_AVG, 0, 0);

        // waveforms are large: at most one per WAVE_PERIOD_MS
        const uint64_t nowMs = t2 / 1000;
        const uint64_t waveMs = static_cast<uint64_t>(getInt32(P_WAVE_MS));
        // Waveforms are thousands of numbers per pulse: sending every one to every
        // client could flood the network, so they are rate-limited.
        if(waveMs == 0 || nowMs - lastWaveMs_ >= waveMs)
        {
            lastWaveMs_ = nowMs;
            setFloat64Array(P_AMP, amp_);
            setFloat64Array(P_PHASE, phase_);
        }
        setString(P_STATUS, "running");
        setAlarm(P_STATUS, 0, 0);
        publish();
    }

    /**
     * @brief Count the error, raise the alarm, reset the DMA for the next
     *        pulse.
     */
    void fail(int counter, const std::string& status, const char* alarm)
    {
        setInt32(counter, getInt32(counter) + 1);
        setString(P_STATUS, status);
        setAlarm(P_STATUS, 2, alarm, status);
        publish();
        PVA_LOG(LogLevel::WARN, "llrf %s: %s", name().c_str(), status.c_str());
        if(!engine_->reset(true))
        {
            setString(P_STATUS, "error: DMA reset");
            setAlarm(P_STATUS, 3, "COMM", "the AXI DMA does not come out of reset");
            publish();
        }
    }

    /**
     * @brief Write the settings to the core: samples, trigger period,
     *        setpoints, run and interrupt enable.
     */
    void applySettings()
    {
        core_->write32(REG_SAMPLES, static_cast<uint32_t>(getInt32(P_SAMPLES)));
        core_->write32(REG_TRIG_PERIOD, static_cast<uint32_t>(getInt32(P_TRIG_US)));
        writeSetpoints();
        core_->write32(REG_CTRL, getInt32(P_RUN) ? CTRL_RUN | CTRL_IRQ_EN : 0u);
    }

    /**
     * @brief Write the amplitude (as a fraction of AMP_CAL, 16 bits) and phase
     *        (degrees as 16 bits) setpoints.
     */
    void writeSetpoints()
    {
        const double fs = getFloat64(P_AMP_CAL);
        double a = fs > 0 ? getFloat64(P_AMP_SP) / fs : 0.0;
        a = a < 0 ? 0 : a > 1 ? 1 : a;
        double p = std::fmod(getFloat64(P_PHASE_SP), 360.0);
        if(p < 0)
            p += 360.0;
        core_->write32(REG_AMP_SP, static_cast<uint32_t>(std::lround(a * 65535.0)));
        core_->write32(REG_PHASE_SP, static_cast<uint32_t>(std::lround(p / 360.0 * 65536.0)) & 0xFFFFu);
    }

    /** @brief Set the counters to 0. */
    void resetCounters()
    {
        const int counters[] = { P_PULSES, P_MISSED, P_DMA_ERRORS, P_TIMEOUTS };
        for(int c : counters)
            setInt32(c, 0);
    }

    std::string device_, dmaDevice_;
    uint32_t lengthWidth_ = 14, dataWidth_ = 32, maxSamples_ = 0;
    hal::Region* core_ = 0;
    axidma::Engine* engine_ = 0;
    hal::Interrupt* irqPulse_ = 0;
    hal::Interrupt* irqDma_ = 0;
    hal::DmaBuffer* buffer_ = 0;
    hal::Event* pulseEvent_ = 0;
    hal::Event* dmaEvent_ = 0;
    pva::osal::ITask* task_ = 0;
    pva::osal::Atomic<uint32_t> pulseStatus_, dmaStatus_;
    uint32_t lastCount_ = 0;
    bool haveLast_ = false;
    uint64_t lastWaveMs_ = 0;
    std::vector<double> amp_, phase_;          ///< reused: no allocation per pulse after the first

    int P_RUN, P_SAMPLES, P_TRIG_US, P_AMP_SP, P_PHASE_SP, P_AMP_CAL, P_WIN_START, P_WIN_LEN, P_WAVE_MS,
        P_TIMEOUT_MS, P_RESET, P_AMP, P_PHASE, P_AMP_AVG, P_AMP_RMS, P_PHASE_AVG, P_PHASE_RMS, P_PULSES, P_FPGA_CNT,
        P_MISSED, P_DMA_ERRORS, P_TIMEOUTS, P_DMA_US, P_PROC_US, P_IRQ_PULSE, P_IRQ_DMA, P_STATUS;
};

/** @brief The factory: the board file's "driver = llrf-acq llrf0" calls it. */
Driver* makeLlrfAcq(const std::string& instance, const hal::DeviceDesc& device, std::string& error)
{
    LlrfAcq* d = new LlrfAcq(instance, device);
    if(!d->init(error))
    {
        // keep the driver: its records then show the problem as an alarm
        d->setString(d->findParam("STATUS"), "error: " + error);
        d->setAlarm(d->findParam("STATUS"), 3, "COMM", error);
        PVA_LOG(LogLevel::ERROR, "llrf %s: %s", instance.c_str(), error.c_str());
        error.clear();
    }
    return d;
}

} // namespace

void registerLlrfAcq()
{
    Driver::registerType("llrf-acq", &makeLlrfAcq);
#if defined(PARAS_HAL_BACKEND_SIM)
    registerLlrfSimModels();
#endif
}

} // namespace llrf
