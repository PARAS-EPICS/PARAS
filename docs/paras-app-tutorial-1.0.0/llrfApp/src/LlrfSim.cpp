// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file LlrfSim.cpp
 * @brief Sim models for llrfApp on the PC (HAL sim backend, Linux builds only):
 *
 *   "llrf-core"  the LLRF core of LlrfRegs.h: internal trigger, a cavity-like
 *                pulse (fill, flat top, decay) at the amplitude and phase
 *                setpoints with noise, packed I/Q into a one-pulse FIFO,
 *                ST_PULSE / ST_OVERFLOW and the "pulse" interrupt line.
 *   "llrf-dma"   the S2MM side of an AXI DMA 7.1 in simple mode, fed from
 *                that FIFO ("sim.source = \<core device>").
 *
 * The driver code is the same as on the board: only the board file differs
 * (sim.model keys). Interrupts have level semantics: the handler must clear
 * the source, as on the ZynqMP GIC.
 */
#if defined(PARAS_HAL_BACKEND_SIM)

#include "LlrfAcq.h"
#include "LlrfRegs.h"

#include "AxiDma.h"
#include "HalSim.h"

#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <sstream>
#include <vector>

namespace llrf {
namespace {

namespace hal = paras::hal;
namespace sim = paras::hal::sim;
using namespace paras::axidma;

/* The AXI4-Stream FIFO between the core and the DMA: one pulse deep. */
/**
 * @brief The two models share the FIFO, as the core and the DMA share it in the
 *        FPGA: the core puts a pulse in, the DMA model takes it out.
 */
struct Fifo
{
    std::mutex mutex;
    bool full = false;
    std::vector<uint32_t> words;
};

/**
 * @brief The FIFO of core `core`, shared by its model and the DMA model that
 *        reads it (made on first use).
 */
Fifo& fifo(const std::string& core)
{
    static std::mutex m;
    static std::map<std::string, Fifo*> all;
    std::lock_guard<std::mutex> g(m);
    Fifo*& f = all[core];
    if(f == 0)
        f = new Fifo();
    return *f;
}

// ---- "llrf-core" ----
/**
 * @brief Model of the "llrf-core" registers: trigger generator, pulse synthesis
 *        into the FIFO and the pulse interrupt.
 */
class CoreModel : public sim::Model
{
public:
    /** @brief A core model for `d` (irq.pulse, sim.noise ...). */
    explicit CoreModel(const hal::DeviceDesc& d) : fifo_(fifo(d.name))
    {
        uint64_t v = 0;
        irq_ = d.number("irq.pulse", v) ? static_cast<int>(v) : -1;
        if(d.number("sim.noise", v))
            noise_ = static_cast<double>(v);         // counts rms
    }

    uint32_t read32(uint32_t offset) override
    {
        switch(offset)
        {
        case REG_ID: return ID_VALUE;
        case REG_CTRL: return ctrl_;
        case REG_STATUS: return status_;
        case REG_PULSE_CNT: return count_;
        case REG_SAMPLES: return samples_;
        case REG_PULSE_SAMPLES: return pulseSamples_;
        case REG_TRIG_PERIOD: return periodUs_;
        case REG_AMP_SP: return ampSp_;
        case REG_PHASE_SP: return phaseSp_;
        default: return 0;
        }
    }

    void write32(uint32_t offset, uint32_t value) override
    {
        switch(offset)
        {
        case REG_CTRL:
        {
            const bool wasRunning = (ctrl_ & CTRL_RUN) != 0;
            ctrl_ = value & (CTRL_RUN | CTRL_IRQ_EN);
            if(!wasRunning && (ctrl_ & CTRL_RUN))
                arm();
            break;
        }
        case REG_STATUS: status_ &= ~(value & (ST_PULSE | ST_OVERFLOW)); break;
        case REG_SAMPLES: samples_ = value < 1 ? 1 : value > MAX_SAMPLES ? MAX_SAMPLES : value; break;
        case REG_TRIG_PERIOD: periodUs_ = value; break;
        case REG_AMP_SP: ampSp_ = value & 0xFFFFu; break;
        case REG_PHASE_SP: phaseSp_ = value & 0xFFFFu; break;
        default: break;
        }
        updateLine();
    }

    std::string report() const override
    {
        std::ostringstream o;
        o << "llrf-core model: " << count_ << " triggers, period " << periodUs_ << " us";
        return o.str();
    }

private:
    /**
     * @brief Schedule the next internal trigger (none when the period is 0:
     *        external trigger).
     */
    void arm()
    {
        if(periodUs_ == 0 || armed_)
            return;                           // 0: external trigger, none in sim
        armed_ = true;
        sim::runAfter(this, periodUs_, [this]() { trigger(); });
    }

    /**
     * @brief A trigger: if running, synthesise one pulse into the FIFO, raise
     *        the interrupt and arm again.
     */
    void trigger()
    {
        armed_ = false;
        if(!(ctrl_ & CTRL_RUN))
            return;
        ++count_;
        {
            std::lock_guard<std::mutex> g(fifo_.mutex);
            if(fifo_.full)
                status_ |= ST_OVERFLOW;           // the last pulse was not read: drop this one
            else
            {
                fill(fifo_.words);
                fifo_.full = true;
                pulseSamples_ = samples_;
                status_ |= ST_PULSE;
            }
        }
        updateLine();
        arm();
    }

    /* A cavity-like pulse: fill (tau = n/12), flat top, decay after 3/4. */
    /**
     * @brief Shape of a pulse in a resonant cavity: the field rises as 1 -
     *        exp(-t/tau) while the RF drive is on, stays at the setpoint, then
     *        decays as exp(-t/tau) when the drive stops.
     */
    void fill(std::vector<uint32_t>& out)
    {
        const uint32_t n = samples_;
        out.resize(n);
        const double kPi = 3.14159265358979323846;
        const double a0 = ampSp_ / 65535.0 * 32767.0 * 0.95;
        const double ph = phaseSp_ / 65536.0 * 2.0 * kPi;
        const double tau = n / 12.0;
        const uint32_t off = n * 3 / 4;
        const double aOff = a0 * (1.0 - std::exp(-static_cast<double>(off) / tau));
        for(uint32_t k = 0; k < n; ++k)
        {
            const double a = k < off ? a0 * (1.0 - std::exp(-static_cast<double>(k) / tau))
                                     : aOff * std::exp(-static_cast<double>(k - off) / tau);
            const double i = a * std::cos(ph) + noise_ * gauss();
            const double q = a * std::sin(ph) + noise_ * gauss();
            out[k] = (static_cast<uint32_t>(clamp16(i)) & 0xFFFFu) | (static_cast<uint32_t>(clamp16(q)) << 16);
        }
    }

    /** @brief `v` rounded and clamped to the int16 range. */
    static int16_t clamp16(double v)
    {
        return static_cast<int16_t>(v > 32767 ? 32767 : v < -32768 ? -32768 : std::lround(v));
    }

    /** @brief Deterministic noise (no rand(): runs repeat exactly). */
    double gauss()
    {
        double s = 0;
        for(int k = 0; k < 4; ++k)
        {
            lfsr_ ^= lfsr_ << 13;
            lfsr_ ^= lfsr_ >> 17;
            lfsr_ ^= lfsr_ << 5;
            s += (lfsr_ & 0xFFFFu) / 65535.0;
        }
        return (s - 2.0) * 1.7320508;          // ~unit variance
    }

    void updateLine()
    {
        if(irq_ >= 0)
            sim::setLevel(static_cast<unsigned>(irq_), (status_ & ST_PULSE) && (ctrl_ & CTRL_IRQ_EN));
    }

    Fifo& fifo_;
    int irq_ = -1;
    double noise_ = 30.0;
    uint32_t ctrl_ = 0, status_ = 0, count_ = 0, samples_ = 2048, pulseSamples_ = 0;
    uint32_t periodUs_ = 100000, ampSp_ = 0, phaseSp_ = 0;
    uint32_t lfsr_ = 0x12345678u;
    bool armed_ = false;
};

/* ---- "llrf-dma": S2MM of an AXI DMA, simple mode --------------------------- */
/**
 * @brief The DMA as the driver sees it: the S2MM registers of an AXI DMA in
 *        simple mode (control, status, destination address, length).
 *
 * Writing the length starts a transfer; the model copies the pulse into the
 * destination buffer at about the real speed, then sets the done bit and raises
 * its interrupt.
 */
class DmaModel : public sim::Model
{
public:
    /**
     * @brief A DMA model for `d`, reading the FIFO of sim.source (default
     *        llrf0).
     */
    explicit DmaModel(const hal::DeviceDesc& d) : fifo_(fifo(d.value("sim.source", "llrf0")))
    {
        uint64_t v = 0, width = 14;
        irq_ = d.number("irq.s2mm", v) ? static_cast<int>(v) : -1;
        d.number("dma.length-width", width);
        lengthMask_ = static_cast<uint32_t>((1ull << width) - 1);
        reset();
    }

    uint32_t read32(uint32_t offset) override
    {
        if(offset < S2MM_OFFSET)
            return 0;                         // no MM2S channel in this design
        switch(offset - S2MM_OFFSET)
        {
        case DMACR: return cr_;
        case DMASR: return sr_;
        case ADDR: return static_cast<uint32_t>(addr_);
        case ADDR_MSB: return static_cast<uint32_t>(addr_ >> 32);
        case LENGTH: return length_;
        default: return 0;
        }
    }

    void write32(uint32_t offset, uint32_t value) override
    {
        if(offset < S2MM_OFFSET)
        {
            if(offset == DMACR && (value & CR_RESET))
                reset();                      // either channel's reset bit resets the core
            return;
        }
        switch(offset - S2MM_OFFSET)
        {
        case DMACR:
            if(value & CR_RESET)
            {
                reset();
                break;
            }
            cr_ = value & (CR_RS | CR_IOC_IRQ_EN | CR_ERR_IRQ_EN | 0x00FF0000u);
            if((cr_ & CR_RS) && (sr_ & SR_HALTED))
                sr_ = (sr_ & ~SR_HALTED) | SR_IDLE;
            break;
        case DMASR: sr_ &= ~(value & SR_IRQS); break;
        case ADDR: addr_ = (addr_ & ~0xFFFFFFFFull) | value; break;
        case ADDR_MSB: addr_ = (addr_ & 0xFFFFFFFFull) | (static_cast<uint64_t>(value) << 32); break;
        case LENGTH:
            length_ = value & lengthMask_;
            begin();
            break;
        default: break;
        }
        updateLine();
    }

    std::string report() const override { return "llrf-dma model (S2MM)"; }

private:
    /**
     * @brief Reset the channel: halted, no transfer; a pending step of the old
     *        transfer is ignored.
     */
    void reset()
    {
        cr_ = 0x00010000u;
        sr_ = SR_HALTED;
        length_ = 0;
        active_ = false;
        ++generation_;                        // a pending step of the old transfer does nothing
        updateLine();
    }

    /**
     * @brief Start a transfer when running and idle; a bad length or address
     *        ends in an error, as the real core does.
     */
    void begin()
    {
        if(!(cr_ & CR_RS) || (sr_ & SR_HALTED) || active_)
            return;
        sr_ &= ~SR_IDLE;
        if(length_ == 0 || (length_ & 3u) || (addr_ & 3u) || sim::deviceMemory(addr_, length_) == 0)
        {
            sr_ |= (length_ == 0 || (length_ & 3u) || (addr_ & 3u) ? SR_INT_ERR : SR_DEC_ERR) | SR_HALTED | SR_ERR_IRQ;
            cr_ &= ~CR_RS;
            return;
        }
        active_ = true;
        const unsigned gen = generation_;
        sim::runAfter(this, 20, [this, gen]() { step(gen); });
    }

    /** @brief Wait for a packet in the FIFO, then move it at ~400 MB/s. */
    void step(unsigned gen)
    {
        if(gen != generation_ || !active_)
            return;
        std::vector<uint32_t> packet;
        {
            std::lock_guard<std::mutex> g(fifo_.mutex);
            if(!fifo_.full)
            {
                sim::runAfter(this, 50, [this, gen]() { step(gen); });     // stream not ready yet
                return;
            }
            packet.swap(fifo_.words);
            fifo_.full = false;
        }
        const uint32_t bytes = static_cast<uint32_t>(packet.size() * 4);
        active_ = false;
        if(bytes > length_)
        {
            sr_ |= SR_INT_ERR | SR_HALTED | SR_ERR_IRQ;     // packet longer than the buffer
            cr_ &= ~CR_RS;
        }
        else
        {
            std::memcpy(sim::deviceMemory(addr_, bytes), packet.data(), bytes);
            length_ = bytes;                                // bytes received
            sr_ |= SR_IDLE | SR_IOC_IRQ;
        }
        sim::runAfter(this, bytes / 400 + 1, [this]() { updateLine(); });
    }

    void updateLine()
    {
        if(irq_ >= 0)
            sim::setLevel(static_cast<unsigned>(irq_), ((sr_ & SR_IOC_IRQ) && (cr_ & CR_IOC_IRQ_EN)) ||
                                                           ((sr_ & SR_ERR_IRQ) && (cr_ & CR_ERR_IRQ_EN)));
    }

    Fifo& fifo_;
    int irq_ = -1;
    uint32_t lengthMask_ = 0x3FFF, cr_ = 0, sr_ = SR_HALTED, length_ = 0;
    uint64_t addr_ = 0;
    bool active_ = false;
    unsigned generation_ = 0;
};

/** @brief Factory of the "llrf-core" model. */
sim::Model* makeCore(const hal::DeviceDesc& d, std::string&) { return new CoreModel(d); }
/** @brief Factory of the "llrf-dma" model. */
sim::Model* makeDma(const hal::DeviceDesc& d, std::string&) { return new DmaModel(d); }

} // namespace

void registerLlrfSimModels()
{
    sim::registerModel("llrf-core", &makeCore);
    sim::registerModel("llrf-dma", &makeDma);
}

} // namespace llrf

#endif // PARAS_HAL_BACKEND_SIM
