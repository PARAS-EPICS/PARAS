// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file adcDriver.cpp
 * @brief adcDriver: see adcDriver.h for the register map, board keys and
 *        parameters.
 *
 * Only the HAL and the OSAL are used, so the same code runs on the board
 * (zynqmp backend) and on a PC (sim backend, adcSim.cpp).
 *
 * Where to change what:
 *   registers, bits          adcDriver.h, namespace reg
 *   parameters               the constructor (addParam) and adc.db
 *   hardware set-up          init() (no waiting there) and start()
 *   what a write does        writeInt32() (add writeFloat64/writeString if needed)
 *   what one block is        readBlock()
 *   the device on a PC       adcSim.cpp
 */
#include "adcDriver.h"

#include "Hal.h"
#include "OSALTask.h"
#include "OSALTime.h"
#include "PVALog.h"

#include <cstdio>
#include <sstream>

namespace adc {

/**
 * @brief The HAL (hardware abstraction layer) gives registers (Region),
 *        interrupts and events with one API.
 *
 * Which device is where comes from the board file (board.hal), so the code has
 * no addresses in it. On a PC the "sim" backend gives the same API over a
 * simulated device (adcSim.cpp).
 */
namespace hal = paras::hal;

/**
 * @brief The constructor only declares the parameters (name, type, writable)
 *        and reads the optional board keys, each checked for range; a missing
 *        or bad key keeps the default.
 *
 * No hardware is touched yet.
 */
Driver::Driver(const std::string& name, const hal::DeviceDesc& device)
    : paras::Driver(name), device_(device.name), regs_(0), irq_(0), dataReady_(0), task_(0),
      stop_(false), irqs_(0), samples_(256), pollMs_(10), timeoutMs_(1000)
{
    P_RUN = addParam("RUN", Int32, true);
    P_GAIN = addParam("GAIN", Int32, true);
    P_VALUE = addParam("VALUE", Float64);
    P_WAVE = addParam("WAVE", Float64Array);
    P_COUNT = addParam("COUNT", Int32);
    P_IRQS = addParam("IRQS", Int32);
    P_MISSED = addParam("MISSED", Int32);
    P_ID = addParam("ID", Int32);
    P_MODE = addParam("MODE", String);
    P_STATUS = addParam("STATUS", String);

    uint64_t v = 0;
    if(device.number("samples", v) && v >= 1 && v <= 4096)
        samples_ = static_cast<uint32_t>(v);
    if(device.number("poll-ms", v) && v >= 1)
        pollMs_ = static_cast<uint32_t>(v);
    if(device.number("timeout-ms", v) && v >= 1)
        timeoutMs_ = static_cast<uint32_t>(v);
    block_.assign(samples_, 0.0);
}

Driver::~Driver()
{
    stop();
    delete dataReady_;
}

/**
 * @brief Map the registers and check the region is large enough for the block,
 *        take the interrupt if the board file gives one, then put the device in
 *        a known state.
 *
 * Everything here is quick: init() runs while the IOC starts.
 */
bool Driver::init(std::string& error)
{
    hal::Board& b = hal::board();
    regs_ = b.region(device_, error);                        // "regs = <base> <size>"
    if(regs_ == 0)
        return false;
    if(regs_->size() < reg::DATA + 4u * samples_)
    {
        error = "regs too small for samples = " + std::to_string(samples_);
        regs_ = 0;
        return false;
    }
    const hal::DeviceDesc* d = b.device(device_);
    if(d != 0 && d->keys.count("irq") != 0)
    {
        irq_ = b.interrupt(device_, "", error);              // "irq = <n>"
        if(irq_ == 0)
            return false;
    }
    dataReady_ = hal::createEvent();
    if(dataReady_ == 0)
    {
        error = "out of memory for the event";
        return false;
    }

    /* A known state: stopped, interrupt off, nothing pending. */
    regs_->write32(reg::CONTROL, 0);
    // Write 1 to clear any DATA_READY left from before (rw1c).
    regs_->write32(reg::STATUS, reg::STATUS_DATA_READY);
    regs_->write32(reg::GAIN, 1);

    // Initial values of every parameter, so records start defined.
    setInt32(P_RUN, 0);
    setInt32(P_GAIN, 1);
    setFloat64(P_VALUE, 0.0);
    setFloat64Array(P_WAVE, block_);
    setInt32(P_COUNT, 0);
    setInt32(P_IRQS, 0);
    setInt32(P_MISSED, 0);
    setInt32(P_ID, static_cast<int32_t>(regs_->read32(reg::ID)));
    setString(P_MODE, irq_ != 0 ? "interrupt" : "polling");
    setString(P_STATUS, "not started");
    return true;
}

/**
 * @brief Called once the records are initialised.
 *
 * Only now is the interrupt enabled: an interrupt before the records exist
 * would have nobody to tell.
 */
bool Driver::start(std::string& error)
{
    if(regs_ == 0)
    {
        error = "not initialized";
        return false;
    }
    if(irq_ != 0)
    {
        if(!irq_->attach(&Driver::onInterrupt, this) || !irq_->enable())
        {
            error = "cannot attach or enable interrupt " + std::to_string(irq_->number());
            return false;
        }
        // modify32(offset, clear, set): read, clear these bits, set those, write
        // back, so the other bits of CONTROL keep their values.
        regs_->modify32(reg::CONTROL, 0, reg::CONTROL_IRQ_EN);
    }
    setString(P_STATUS, "idle");
    publish();

    /* The bottom half of the interrupt: above the scan tasks and the
     * network (docs/PRIORITIES.md). It must block (wait or sleep) in every
     * pass, or every lower-priority task stops. */
    task_ = pva::osal::createTask([this]() { acquisitionTask(); }, "adc", 0,
                                  pva::osal::kPriorityAcquisition);
    if(task_ == 0 || !task_->start())
    {
        error = "cannot start the acquisition task";
        return false;
    }
    return true;
}

/**
 * @brief Set stop_, wake the task (it may be waiting for data), wait for it to
 *        end, then stop the device and its interrupt.
 */
void Driver::stop()
{
    if(task_ == 0)
        return;
    stop_.store(true);
    if(dataReady_ != 0)
        dataReady_->signal();
    task_->join();
    delete task_;
    task_ = 0;
    if(regs_ != 0)
        regs_->write32(reg::CONTROL, 0);
    if(irq_ != 0)
        irq_->disable();
}

/* ISR context: registers, atomics and Event::signalFromIsr() only. The line
 * is level-triggered: acknowledge the device before returning. */
/**
 * @brief Runs in interrupt context: no locks, no memory allocation, no logging,
 *        nothing that can block.
 *
 * Acknowledge the device (or a level-triggered line fires again at once),
 * count, and wake the acquisition task, which does the real work at task level
 * ("top half / bottom half").
 */
void Driver::onInterrupt(void* self)
{
    Driver* d = static_cast<Driver*>(self);
    d->regs_->write32(reg::STATUS, reg::STATUS_DATA_READY);
    ++d->irqs_;
    d->dataReady_->signalFromIsr();
}

/**
 * @brief A client put to a RUN or GAIN record arrives here, on the record's
 *        processing thread.
 *
 * Range checks happen before touching the hardware; returning false gives the
 * record a WRITE alarm with `error` as text.
 */
bool Driver::writeInt32(int index, int32_t value, std::string& error)
{
    if(regs_ == 0)
    {
        error = "no hardware (see STATUS)";
        return false;
    }
    if(index == P_RUN)
    {
        regs_->modify32(reg::CONTROL, reg::CONTROL_RUN, value != 0 ? reg::CONTROL_RUN : 0);
        setString(P_STATUS, value != 0 ? "running" : "idle");
        setAlarm(P_STATUS, 0, "NO_ALARM");
        publish();
    }
    else if(index == P_GAIN)
    {
        if(value < 1 || value > 64)
        {
            error = "GAIN must be 1..64";
            return false;                             // the record gets a WRITE alarm
        }
        regs_->write32(reg::GAIN, static_cast<uint32_t>(value));
    }
    // The base class stores the new value in the parameter and time-stamps it.
    return paras::Driver::writeInt32(index, value, error);    // keep the value
}

/**
 * @brief The registers hold 32-bit signed values: read as uint32_t, cast to
 *        int32_t to keep the sign, then to double for the parameter.
 */
void Driver::readBlock()
{
    for(uint32_t k = 0; k < samples_; ++k)
        block_[k] = static_cast<double>(static_cast<int32_t>(regs_->read32(reg::DATA + 4u * k)));
    setFloat64Array(P_WAVE, block_);
    setFloat64(P_VALUE, static_cast<double>(static_cast<int32_t>(regs_->read32(reg::VALUE))));
    setInt32(P_COUNT, static_cast<int32_t>(regs_->read32(reg::COUNT)));
}

/**
 * @brief The acquisition loop.
 *
 * With an interrupt it waits for the handler's signal (at most 100 ms, so stop_
 * is noticed); without one it polls STATUS. A block is read only while RUN is
 * set. If RUN is set and no block comes for timeoutMs_, STATUS goes to
 * TIMEOUT/MAJOR once, and back to NO_ALARM with the next block.
 */
void Driver::acquisitionTask()
{
    uint64_t lastData = pva::osal::monotonicMilliseconds();
    bool late = false;
    while(!stop_.load())
    {
        bool ready;
        if(irq_ != 0)
            ready = dataReady_->wait(100);            // the handler acknowledged STATUS
        else
        {
            pva::osal::sleepMilliseconds(pollMs_);
            ready = (regs_->read32(reg::STATUS) & reg::STATUS_DATA_READY) != 0;
            if(ready)
                regs_->write32(reg::STATUS, reg::STATUS_DATA_READY);
        }
        if(stop_.load())
            break;

        const uint64_t now = pva::osal::monotonicMilliseconds();
        const bool running = getInt32(P_RUN) != 0;
        if(ready && running)
        {
            readBlock();
            setInt32(P_IRQS, static_cast<int32_t>(irqs_.load()));
            if(late)
            {
                setString(P_STATUS, "running");
                setAlarm(P_STATUS, 0, "NO_ALARM");
                late = false;
            }
            publish();                                // I/O Intr records process once
            lastData = now;
        }
        else if(!running)
            lastData = now;
        else if(!late && now - lastData > timeoutMs_)
        {
            late = true;
            setInt32(P_MISSED, getInt32(P_MISSED) + 1);
            setString(P_STATUS, "error: no data");
            setAlarm(P_STATUS, 2, "TIMEOUT", "no block for " + std::to_string(timeoutMs_) + " ms");
            publish();
        }
    }
}

/**
 * @brief What dbior (the IOC shell's driver report) prints for this driver.
 */
std::string Driver::report() const
{
    std::ostringstream o;
    o << "    device " << device_ << ", " << samples_ << " samples, ";
    if(irq_ != 0)
        o << "interrupt #" << irq_->number() << " x" << irq_->count();
    else
        o << "polling every " << pollMs_ << " ms";
    if(regs_ != 0)
    {
        char b[64];
        std::snprintf(b, sizeof b, ", regs 0x%llx", static_cast<unsigned long long>(regs_->base()));
        o << b;
        if(regs_->faults() != 0)
            o << " (" << regs_->faults() << " bad accesses)";
    }
    o << "\n" << paras::Driver::report();
    return o.str();
}

namespace {

/**
 * @brief The factory: the IOC calls it for each "driver = adc \<instance>" line
 *        of the board file.
 *
 * On an init failure the driver is kept anyway, with the reason in STATUS and a
 * COMM/INVALID alarm: an operator then sees on the screen why the device does
 * not work, instead of an IOC that did not start.
 */
paras::Driver* makeDriver(const std::string& instance, const hal::DeviceDesc& device, std::string& error)
{
    Driver* d = new Driver(instance, device);
    std::string why;
    if(!d->init(why))
    {
        /* Keep the driver: its records then show the problem as an alarm. */
        const int status = d->findParam("STATUS");
        d->setString(status, "error: " + why);
        d->setAlarm(status, 3, "COMM", why);
        PVA_LOG(LogLevel::ERROR, "adc %s: %s", instance.c_str(), why.c_str());
    }
    (void)error;
    return d;
}

} // namespace

bool registerDriver()
{
    registerSimModel();
    return paras::Driver::registerType("adc", &makeDriver);
}

} // namespace adc
