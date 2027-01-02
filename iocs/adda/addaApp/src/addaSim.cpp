// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file addaSim.cpp
 * @brief Sim model "adda-sim": the template device in software, for the HAL sim
 *        backend (PC builds), so the driver, its records and its tests run
 *        without hardware.
 *
 * Board file (nohw.hal):
 *
 *   sim.model     = adda-sim
 *   sim.period-ms = 100        one block every period while RUN is set
 *   sim.plant-tau-ms = 0       first-order lag from the DAC to the ADC input
 *
 * A block is GAIN x (the DAC output + a sine of amplitude 1000), with a little
 * noise: the ADC input is wired to the DAC output (loopback). VALUE is its
 * mean, so VALUE = GAIN x DAC_RB; COUNT counts blocks. DATA_READY raises the
 * interrupt line
 * (level) while IRQ_EN is set, as the PL IP would. Keep the model in step
 * with the real device when you change the register map: the driver's tests
 * run against it.
 *
 * On the board (zynqmp backend) this file compiles to an empty
 * registerSimModel().
 */
#include "addaDriver.h"

// Compiled only for the sim backend (PC builds); see the #else at the end.
#if defined(PARAS_HAL_BACKEND_SIM)

#include "HalSim.h"

#include <chrono>
#include <cmath>
#include <vector>

namespace adda {

namespace {

namespace sim = paras::hal::sim;

/**
 * @brief A sim::Model is a device in software.
 *
 * The HAL sim backend calls read32()/write32() whenever the driver accesses the
 * device's registers, so the driver code cannot tell it from hardware. The
 * model's own "clock" (runAfter) and interrupt line (setLevel) complete the
 * picture.
 */
class Model : public sim::Model
{
public:
    /** @brief A model for `device` (irq, sim.period-ms, ...). */
    explicit Model(const paras::hal::DeviceDesc& device)
        : control_(0), status_(0), gain_(1), count_(0), value_(0), phase_(0), seed_(12345u), irq_(-1),
          periodUs_(100000), samples_(256), pending_(false), dacSp_(0), dacRate_(0), dacRb_(0.0),
          last_(std::chrono::steady_clock::now()), tauS_(0.0), plant_(0.0)
    {
        uint64_t v = 0;
        if(device.number("irq", v))
            irq_ = static_cast<int>(v);
        if(device.number("sim.period-ms", v) && v >= 1)
            periodUs_ = static_cast<uint32_t>(v * 1000u);
        if(device.number("samples", v) && v >= 1 && v <= 4096)
            samples_ = static_cast<uint32_t>(v);
        if(device.number("sim.plant-tau-ms", v))
            tauS_ = static_cast<double>(v) / 1000.0;
        data_.assign(samples_, 0);
    }

    /**
     * @brief What the driver reads at each register offset, like the address
     *        decoder of the FPGA IP.
     */
    uint32_t read32(uint32_t offset) override
    {
        switch(offset)
        {
        case reg::CONTROL: return control_;
        case reg::STATUS: advanceDac(); return status_ | (dacBusy() ? reg::STATUS_DAC_BUSY : 0u);
        case reg::GAIN: return gain_;
        case reg::COUNT: return count_;
        case reg::VALUE: return static_cast<uint32_t>(value_);
        case reg::ID: return reg::ID_VALUE;
        case reg::DAC_SP: return static_cast<uint32_t>(dacSp_);
        case reg::DAC_RB: advanceDac(); return static_cast<uint32_t>(static_cast<int32_t>(std::lround(dacRb_)));
        case reg::DAC_RATE: return dacRate_;
        case reg::ADC_IN: advanceDac(); return static_cast<uint32_t>(static_cast<int32_t>(std::lround(gain_ * plant_ + noiseCounts(20))));
        default: break;
        }
        if(offset >= reg::DATA && (offset - reg::DATA) / 4u < samples_)
            return static_cast<uint32_t>(data_[(offset - reg::DATA) / 4u]);
        return 0;
    }

    void write32(uint32_t offset, uint32_t value) override
    {
        switch(offset)
        {
        case reg::CONTROL:
        {
            const bool wasRunning = (control_ & reg::CONTROL_RUN) != 0;
            control_ = value & (reg::CONTROL_RUN | reg::CONTROL_IRQ_EN);
            if(!wasRunning && (control_ & reg::CONTROL_RUN) != 0)
                count_ = 0;
            schedule();
            break;
        }
        case reg::STATUS: status_ &= ~(value & reg::STATUS_DATA_READY); break;   // write 1 to clear
        case reg::GAIN: gain_ = value; break;
        case reg::DAC_SP: advanceDac(); dacSp_ = static_cast<int32_t>(value); if(dacRate_ == 0) dacRb_ = dacSp_; break;
        case reg::DAC_RATE: advanceDac(); dacRate_ = value; break;
        default: break;                                                          // read-only
        }
        updateLine();
    }

    std::string report() const override
    {
        return "      adda-sim: " + std::to_string(count_) + " blocks, period " +
               std::to_string(periodUs_ / 1000u) + " ms";
    }

private:
    /**
     * @brief Ask the sim scheduler to call block() after one period, once at a
     *        time (pending_), and only while RUN is set: like the hardware's
     *        sample clock.
     */
    void schedule()
    {
        if(pending_ || (control_ & reg::CONTROL_RUN) == 0)
            return;
        pending_ = true;
        sim::runAfter(this, periodUs_, [this]() { block(); });
    }

    /* One block (model lock held). */
    /**
     * @brief Make one block: the plant value (the DAC loopback) times GAIN,
     *        with a sine and noise on top, so the block's mean (VALUE) follows
     *        the DAC; then set DATA_READY, which raises the interrupt line if
     *        IRQ_EN is set.
     */
    void block()
    {
        pending_ = false;
        if((control_ & reg::CONTROL_RUN) == 0)
            return;
        advanceDac();
        const double amplitude = 1000.0 * static_cast<double>(gain_);
        const double offset = plant_ * static_cast<double>(gain_);
        int64_t sum = 0;
        for(uint32_t k = 0; k < samples_; ++k)
        {
            seed_ = seed_ * 1103515245u + 12345u;
            const double noise = static_cast<double>((seed_ >> 16) & 0xFF) - 127.5;
            const double x = offset + amplitude * std::sin(phase_ + 6.283185307179586 * k / samples_) + noise;
            data_[k] = static_cast<int32_t>(std::lround(x));
            sum += data_[k];
        }
        phase_ += 0.1;
        value_ = static_cast<int32_t>(sum / static_cast<int64_t>(samples_));
        ++count_;
        status_ |= reg::STATUS_DATA_READY;
        updateLine();
        schedule();
    }

    /* The DAC output moves toward the setpoint at dacRate_ counts/s. */
    /**
     * @brief The DAC output does not jump: it moves towards DAC_SP at DAC_RATE
     *        counts per second, computed from the real time since the last
     *        access.
     *
     * The "plant" (what the ADC measures) follows the DAC output with a
     * first-order lag: x(t+dt) = target + (x(t) - target) * exp(-dt/tau), the
     * exact step response of an RC circuit or a magnet supply.
     */
    void advanceDac()
    {
        const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        const double dt = std::chrono::duration<double>(now - last_).count();
        last_ = now;
        const double target = static_cast<double>(dacSp_);
        if(dacRate_ == 0)
            dacRb_ = target;
        else
        {
            const double step = static_cast<double>(dacRate_) * dt;
            if(std::fabs(target - dacRb_) <= step)
                dacRb_ = target;
            else
                dacRb_ += target > dacRb_ ? step : -step;
        }
        /* The plant: the ADC input follows the DAC output with time
         * constant tau (exact for a constant input over dt). */
        plant_ = tauS_ <= 0.0 ? dacRb_ : dacRb_ + (plant_ - dacRb_) * std::exp(-dt / tauS_);
    }
    /** @brief Uniform noise in -a..a counts (the model's own generator). */
    double noiseCounts(int a)
    {
        seed_ = seed_ * 1103515245u + 12345u;
        return static_cast<double>(static_cast<int32_t>((seed_ >> 16) % (2u * a + 1u)) - a);
    }
    /** @brief True while the DAC readback has not reached the setpoint yet. */
    bool dacBusy() const { return dacRb_ != static_cast<double>(dacSp_); }

    /**
     * @brief A level-triggered interrupt line: high while DATA_READY and IRQ_EN
     *        are both set.
     *
     * The driver's handler clears DATA_READY, which lowers it.
     */
    void updateLine()
    {
        if(irq_ >= 0)
            sim::setLevel(static_cast<unsigned>(irq_),
                          (status_ & reg::STATUS_DATA_READY) != 0 && (control_ & reg::CONTROL_IRQ_EN) != 0);
    }

    uint32_t control_, status_, gain_, count_;
    int32_t value_;
    double phase_;
    uint32_t seed_;
    int irq_;
    uint32_t periodUs_;
    uint32_t samples_;
    bool pending_;
    std::vector<int32_t> data_;
    int32_t dacSp_;
    uint32_t dacRate_;
    double dacRb_;
    std::chrono::steady_clock::time_point last_;
    double tauS_;
    double plant_;
};

/** @brief Factory of the model. */
sim::Model* makeModel(const paras::hal::DeviceDesc& device, std::string& error)
{
    (void)error;
    return new Model(device);
}

} // namespace

/** @brief The board file selects a model by name: "sim.model = adda-sim". */
void registerSimModel()
{
    sim::registerModel("adda-sim", &makeModel);
}

} // namespace adda

#else

namespace adda {
void registerSimModel() {}
} // namespace adda

#endif
