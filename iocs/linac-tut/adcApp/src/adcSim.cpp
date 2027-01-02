// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file adcSim.cpp
 * @brief Sim model "adc-sim": the template device in software, for the HAL sim
 *        backend (PC builds), so the driver, its records and its tests run
 *        without hardware.
 *
 * Board file (nohw.hal):
 *
 *   sim.model     = adc-sim
 *   sim.period-ms = 100        one block every period while RUN is set
 *
 * A block is a sine of amplitude 1000 * GAIN with a little noise; VALUE is
 * its mean, COUNT counts blocks. DATA_READY raises the interrupt line
 * (level) while IRQ_EN is set, as the PL IP would. Keep the model in step
 * with the real device when you change the register map: the driver's tests
 * run against it.
 *
 * On the board (zynqmp backend) this file compiles to an empty
 * registerSimModel().
 */
#include "adcDriver.h"

// Compiled only for the sim backend (PC builds); see the #else at the end.
#if defined(PARAS_HAL_BACKEND_SIM)

#include "HalSim.h"

#include <cmath>
#include <vector>

namespace adc {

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
          periodUs_(100000), samples_(256), pending_(false)
    {
        uint64_t v = 0;
        if(device.number("irq", v))
            irq_ = static_cast<int>(v);
        if(device.number("sim.period-ms", v) && v >= 1)
            periodUs_ = static_cast<uint32_t>(v * 1000u);
        if(device.number("samples", v) && v >= 1 && v <= 4096)
            samples_ = static_cast<uint32_t>(v);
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
        case reg::STATUS: return status_;
        case reg::GAIN: return gain_;
        case reg::COUNT: return count_;
        case reg::VALUE: return static_cast<uint32_t>(value_);
        case reg::ID: return reg::ID_VALUE;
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
        default: break;                                                          // read-only
        }
        updateLine();
    }

    std::string report() const override
    {
        return "      adc-sim: " + std::to_string(count_) + " blocks, period " +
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
     * @brief Make one block: a sine whose amplitude follows GAIN, plus noise
     *        from a small pseudo-random generator; then set DATA_READY, which
     *        raises the interrupt line if IRQ_EN is set.
     */
    void block()
    {
        pending_ = false;
        if((control_ & reg::CONTROL_RUN) == 0)
            return;
        const double amplitude = 1000.0 * static_cast<double>(gain_);
        int64_t sum = 0;
        for(uint32_t k = 0; k < samples_; ++k)
        {
            seed_ = seed_ * 1103515245u + 12345u;
            const double noise = static_cast<double>((seed_ >> 16) & 0xFF) - 127.5;
            const double x = amplitude * std::sin(phase_ + 6.283185307179586 * k / samples_) + noise;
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
};

/** @brief Factory of the model. */
sim::Model* makeModel(const paras::hal::DeviceDesc& device, std::string& error)
{
    (void)error;
    return new Model(device);
}

} // namespace

/** @brief The board file selects a model by name: "sim.model = adc-sim". */
void registerSimModel()
{
    sim::registerModel("adc-sim", &makeModel);
}

} // namespace adc

#else

namespace adc {
void registerSimModel() {}
} // namespace adc

#endif
