// SPDX-License-Identifier: _LICENSE_
/**
 * @file _APPNAME_Sim.cpp
 * @brief Sim model "_APPNAME_-sim": the template device in software, for the
 *        HAL sim backend (PC builds), so the driver, its records and its tests
 *        run without hardware.
 *
 * Board file (nohw.hal):
 *
 *   sim.model     = _APPNAME_-sim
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
#include "_APPNAME_Driver.h"

#if defined(PARAS_HAL_BACKEND_SIM)

#include "HalSim.h"

#include <cmath>
#include <vector>

namespace _APPNAME_ {

namespace {

namespace sim = paras::hal::sim;

/**
 * @brief A simulation of the device, for the host and tests: registers, a data
 *        block every period and an interrupt line.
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
        return "      _APPNAME_-sim: " + std::to_string(count_) + " blocks, period " +
               std::to_string(periodUs_ / 1000u) + " ms";
    }

private:
    /** @brief Produce the next block after one period, while running. */
    void schedule()
    {
        if(pending_ || (control_ & reg::CONTROL_RUN) == 0)
            return;
        pending_ = true;
        sim::runAfter(this, periodUs_, [this]() { block(); });
    }

    /** @brief One block (model lock held). */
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
     * @brief Drive the interrupt line from data-ready and the interrupt enable.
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

void registerSimModel()
{
    sim::registerModel("_APPNAME_-sim", &makeModel);
}

} // namespace _APPNAME_

#else

namespace _APPNAME_ {
void registerSimModel() {}
} // namespace _APPNAME_

#endif
