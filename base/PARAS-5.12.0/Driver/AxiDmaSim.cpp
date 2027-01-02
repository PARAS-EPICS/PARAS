// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file AxiDmaSim.cpp
 * @brief Sim model "axi-dma-loopback": see AxiDmaSim.h.
 */
#include "AxiDmaSim.h"

#include "AxiDma.h"
#include "HalSim.h"

#include <cstdlib>
#include <cstring>
#include <deque>
#include <sstream>

namespace paras {
namespace {

using namespace axidma;
namespace sim = hal::sim;

/** @brief One word in the simulated loopback FIFO, with its TLAST flag. */
struct Word
{
    uint32_t data;
    bool last;
};

/**
 * @brief Model of an AXI DMA whose MM2S stream is looped back to S2MM through a
 *        FIFO, with the transfer speed of the real core and injectable faults.
 */
class AxiDmaModel : public sim::Model
{
public:
    /**
     * @brief A model for device `d` (sim.fifo words, sim.mbps speed, the length
     *        register width).
     */
    explicit AxiDmaModel(const hal::DeviceDesc& d) : fifoWords_(1024), bytesPerUs_(380), fault_(NONE), faultCount_(0),
        stepPending_(false)
    {
        uint64_t v = 0;
        if(d.number("sim.fifo", v) && v > 0) fifoWords_ = static_cast<std::size_t>(v);
        if(d.number("sim.mbps", v) && v > 0) bytesPerUs_ = static_cast<uint32_t>(v);
        uint64_t width = 14;
        d.number("dma.length-width", width);
        lengthMask_ = static_cast<uint32_t>((1ull << width) - 1);
        irq_[MM2S] = d.number("irq.mm2s", v) ? static_cast<int>(v) : -1;
        irq_[S2MM] = d.number("irq.s2mm", v) ? static_cast<int>(v) : -1;
        const std::string fault = d.value("sim.fault");
        if(!fault.empty())
        {
            const std::size_t colon = fault.find(':');
            inject(fault.substr(0, colon), colon == std::string::npos ? 1u
                   : static_cast<unsigned>(std::strtoul(fault.c_str() + colon + 1, 0, 10)));
        }
        resetCore();
    }

    /**
     * @brief Inject fault `name` (decerr, corrupt, stall, noirq, none) for the
     *        next `count` transfers (0: until cleared).
     *
     * @return false for an unknown name
     */
    bool inject(const std::string& name, unsigned count)
    {
        Fault f = name == "decerr" ? DECERR : name == "corrupt" ? CORRUPT : name == "stall" ? STALL
                : name == "noirq" ? NOIRQ : name == "none" ? NONE : BAD;
        if(f == BAD)
            return false;
        fault_ = f;
        faultCount_ = count;
        return true;
    }

    /** @brief Read a register of either channel. */
    uint32_t read32(uint32_t offset) override
    {
        const Ch* c = channel(offset);
        if(c == 0)
            return 0;
        switch(offset - base(offset))
        {
        case DMACR: return c->cr;
        case DMASR: return c->sr;
        case ADDR: return static_cast<uint32_t>(c->addr);
        case ADDR_MSB: return static_cast<uint32_t>(c->addr >> 32);
        case LENGTH: return c->length;
        default: return 0;
        }
    }

    /**
     * @brief Write a register: control (reset, run, interrupt enables), status
     *        (clear interrupts), address and length (starts a transfer).
     */
    void write32(uint32_t offset, uint32_t value) override
    {
        Ch* c = channel(offset);
        if(c == 0)
            return;
        const Direction d = offset >= S2MM_OFFSET ? S2MM : MM2S;
        switch(offset - base(offset))
        {
        case DMACR:
            if(value & CR_RESET)
            {
                resetCore();          // completes at once; the bit reads back 0
                break;
            }
            c->cr = value & (CR_RS | CR_IOC_IRQ_EN | CR_DLY_IRQ_EN | CR_ERR_IRQ_EN | 0x00FF0000u);
            if(value & CR_RS)
            {
                if(c->sr & SR_HALTED)
                    c->sr = (c->sr & ~SR_HALTED) | SR_IDLE;
            }
            else if(!c->active)
                c->sr |= SR_HALTED;
            break;
        case DMASR:
            c->sr &= ~(value & SR_IRQS);
            break;
        case ADDR:
            c->addr = (c->addr & ~0xFFFFFFFFull) | value;
            break;
        case ADDR_MSB:
            c->addr = (c->addr & 0xFFFFFFFFull) | (static_cast<uint64_t>(value) << 32);
            break;
        case LENGTH:
            c->length = value & lengthMask_;
            begin(d);
            break;
        default:
            break;
        }
        updateLines();
    }

    /** @brief FIFO use and speed, for the board report. */
    std::string report() const override
    {
        std::ostringstream o;
        o << "axi-dma-loopback model: fifo " << fifo_.size() << "/" << fifoWords_ << " words, "
          << bytesPerUs_ << " MB/s";
        return o.str();
    }

private:
    /** @brief The faults that can be injected. */
    enum Fault { NONE, DECERR, CORRUPT, STALL, NOIRQ, BAD };

    /** @brief The registers and transfer state of one channel. */
    struct Ch
    {
        uint32_t cr = 0, sr = SR_HALTED, length = 0;
        uint64_t addr = 0;
        bool active = false;
        uint8_t* mem = 0;            ///< device memory of the transfer
        uint32_t done = 0;           ///< bytes moved
        uint32_t total = 0;          ///< bytes programmed
        bool noIrq = false;
        bool stall = false;
    };

    /** @brief The offset of the channel an offset belongs to. */
    static uint32_t base(uint32_t offset) { return offset >= S2MM_OFFSET ? S2MM_OFFSET : 0; }
    /** @brief The channel an offset belongs to, or null past both. */
    Ch* channel(uint32_t offset)
    {
        if(offset >= 2 * S2MM_OFFSET)
            return 0;
        return &ch_[offset >= S2MM_OFFSET ? S2MM : MM2S];
    }

    /** @brief Reset both channels to their power-on values. */
    void resetCore()
    {
        for(int k = 0; k < 2; ++k)
        {
            ch_[k] = Ch();
            ch_[k].cr = 0x00010000u;       // IRQThreshold 1 (reset value)
        }
        updateLines();
    }

    /**
     * @brief True when fault `f` is armed for this transfer (and count it
     *        down).
     */
    bool takeFault(Fault f)
    {
        if(fault_ != f)
            return false;
        if(faultCount_ != 0 && --faultCount_ == 0)
            fault_ = NONE;
        return true;
    }

    /**
     * @brief End channel `d` with error bit `bit`: halted, error interrupt.
     */
    void error(Direction d, uint32_t bit)
    {
        Ch& c = ch_[d];
        c.active = false;
        c.sr = (c.sr & ~SR_IDLE) | bit | SR_HALTED | SR_ERR_IRQ;
        c.cr &= ~CR_RS;
    }

    /**
     * @brief Channel `d` finished: idle, completion interrupt (unless the noirq
     *        fault is on).
     */
    void complete(Direction d)
    {
        Ch& c = ch_[d];
        c.active = false;
        c.sr |= SR_IDLE;
        if(!c.noIrq)
            c.sr |= SR_IOC_IRQ;
        if(d == S2MM)
            c.length = c.done;            // bytes actually received
    }

    /** @brief Start a transfer on channel `d` when it runs and is not busy. */
    void begin(Direction d)
    {
        Ch& c = ch_[d];
        if(!(c.cr & CR_RS) || (c.sr & SR_HALTED) || c.active)
            return;                       // writes to LENGTH of a halted or busy channel do nothing
        c.sr &= ~SR_IDLE;
        if(c.length == 0 || (c.length & 3u) != 0 || (c.addr & 3u) != 0)
        {
            error(d, SR_INT_ERR);
            return;
        }
        c.mem = sim::deviceMemory(c.addr, c.length);
        if(c.mem == 0 || (d == MM2S && takeFault(DECERR)))
        {
            error(d, SR_DEC_ERR);
            return;
        }
        c.active = true;
        c.done = 0;
        c.total = c.length;
        c.noIrq = false;
        c.stall = false;
        if(d == MM2S)
        {
            /* A fault affects one transfer: this packet and the receive
             * armed for it (the driver arms S2MM first). */
            const bool noIrq = takeFault(NOIRQ);
            c.noIrq = noIrq;
            if(ch_[S2MM].active)
                ch_[S2MM].noIrq = noIrq;
            if(takeFault(STALL))
                ch_[S2MM].stall = true;
            corruptNext_ = takeFault(CORRUPT);
        }
        schedule(1);
    }

    /**
     * @brief Run step() after `us` microseconds of simulated transfer time
     *        (once at a time).
     */
    void schedule(uint32_t us)
    {
        if(stepPending_)
            return;
        stepPending_ = true;
        sim::runAfter(this, us, [this]() { step(); });
    }

    /**
     * @brief Move data like the hardware: MM2S into the FIFO while it has room,
     *        S2MM out of it while its buffer has room, a time slice at a time.
     */
    void step()
    {
        stepPending_ = false;
        const uint32_t sliceBytes = bytesPerUs_ * 20;     // 20 us of stream time
        uint32_t moved = 0;
        Ch& tx = ch_[MM2S];
        Ch& rx = ch_[S2MM];
        bool progress = true;
        while(progress && moved < sliceBytes)
        {
            progress = false;
            if(tx.active && fifo_.size() < fifoWords_)
            {
                Word w;
                std::memcpy(&w.data, tx.mem + tx.done, 4);
                if(corruptNext_ && tx.done == (tx.total / 2 & ~3u))
                {
                    w.data ^= 1u << 7;
                    corruptNext_ = false;
                }
                tx.done += 4;
                w.last = tx.done == tx.total;
                fifo_.push_back(w);
                moved += 4;
                progress = true;
                if(w.last)
                    complete(MM2S);
            }
            if(rx.active && !rx.stall && !fifo_.empty())
            {
                const Word w = fifo_.front();
                if(rx.done == rx.total)
                {
                    error(S2MM, SR_INT_ERR);           // packet longer than the buffer
                    break;
                }
                fifo_.pop_front();
                std::memcpy(rx.mem + rx.done, &w.data, 4);
                rx.done += 4;
                progress = true;
                if(w.last)
                    complete(S2MM);
            }
        }
        updateLines();
        const bool more = (tx.active && fifo_.size() < fifoWords_) || (rx.active && !rx.stall && !fifo_.empty());
        if(more)
            schedule(moved / bytesPerUs_ + 1);
    }

    /**
     * @brief Set the interrupt lines from the channels' status and enables.
     */
    void updateLines()
    {
        for(int k = 0; k < 2; ++k)
        {
            if(irq_[k] < 0)
                continue;
            const Ch& c = ch_[k];
            const bool level = ((c.sr & SR_IOC_IRQ) && (c.cr & CR_IOC_IRQ_EN)) ||
                               ((c.sr & SR_ERR_IRQ) && (c.cr & CR_ERR_IRQ_EN));
            sim::setLevel(static_cast<unsigned>(irq_[k]), level);
        }
    }

    Ch ch_[2];
    std::deque<Word> fifo_;
    std::size_t fifoWords_;
    uint32_t bytesPerUs_;
    uint32_t lengthMask_;
    int irq_[2];
    Fault fault_;
    unsigned faultCount_;
    bool corruptNext_ = false;
    bool stepPending_;
};

/** @brief Factory of the "axi-dma-loopback" model. */
sim::Model* makeModel(const hal::DeviceDesc& device, std::string& error)
{
    (void)error;
    return new AxiDmaModel(device);
}

} // namespace

void registerAxiDmaSimModel()
{
    sim::registerModel("axi-dma-loopback", &makeModel);
}

bool axidmaSimInject(const std::string& device, const std::string& fault, unsigned count)
{
    AxiDmaModel* m = dynamic_cast<AxiDmaModel*>(sim::modelOf(device));
    if(m == 0)
        return false;
    /* Under the model lock, like every model access. */
    bool ok = false;
    sim::runAfter(m, 0, [m, fault, count, &ok]() { ok = m->inject(fault, count); });
    sim::idle(1000);
    return ok;
}

} // namespace paras
