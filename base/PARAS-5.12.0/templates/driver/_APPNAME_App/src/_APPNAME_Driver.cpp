// SPDX-License-Identifier: _LICENSE_
/**
 * @file _APPNAME_Driver.cpp
 * @brief _APPNAME_Driver: see _APPNAME_Driver.h for the register map, board
 *        keys and parameters.
 *
 * Only the HAL and the OSAL are used, so the same code runs on the board
 * (zynqmp backend) and on a PC (sim backend, _APPNAME_Sim.cpp).
 *
 * Where to change what:
 *   registers, bits          _APPNAME_Driver.h, namespace reg
 *   parameters               the constructor (addParam) and _APPNAME_.db
 *   hardware set-up          init() (no waiting there) and start()
 *   what a write does        writeInt32() (add writeFloat64/writeString if needed)
 *   what one block is        readBlock()
 *   the device on a PC       _APPNAME_Sim.cpp
 */
#include "_APPNAME_Driver.h"

#include "Hal.h"
#include "OSALTask.h"
#include "OSALTime.h"
#include "PVALog.h"

#include <cstdio>
#include <sstream>

namespace _APPNAME_ {

namespace hal = paras::hal;

/** @brief The driver instance for one device of the board file. */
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
 * @brief Map the device's register region ("regs = \<base> \<size>", large
 *        enough for the data block) and its interrupt ("irq = \<n>"), then put
 *        the hardware in a known state: stopped, interrupt off, nothing
 *        pending.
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
    regs_->write32(reg::STATUS, reg::STATUS_DATA_READY);
    regs_->write32(reg::GAIN, 1);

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
 * @brief Attach and enable the interrupt (and the device's interrupt enable
 *        bit), publish the idle status, then start the acquisition task: the
 *        bottom half of the interrupt, above the scan tasks.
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
        regs_->modify32(reg::CONTROL, 0, reg::CONTROL_IRQ_EN);
    }
    setString(P_STATUS, "idle");
    publish();

    /* The bottom half of the interrupt: above the scan tasks and the
     * network (docs/PRIORITIES.md). It must block (wait or sleep) in every
     * pass, or every lower-priority task stops. */
    task_ = pva::osal::createTask([this]() { acquisitionTask(); }, "_APPNAME_", 0,
                                  pva::osal::kPriorityAcquisition);
    if(task_ == 0 || !task_->start())
    {
        error = "cannot start the acquisition task";
        return false;
    }
    return true;
}

/**
 * @brief Stop and join the task, then stop the device and disable its
 *        interrupt.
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

/**
 * @brief ISR context: registers, atomics and Event::signalFromIsr() only.
 *
 * The line is level-triggered: acknowledge the device before returning.
 */
void Driver::onInterrupt(void* self)
{
    Driver* d = static_cast<Driver*>(self);
    d->regs_->write32(reg::STATUS, reg::STATUS_DATA_READY);
    ++d->irqs_;
    d->dataReady_->signalFromIsr();
}

/**
 * @brief A parameter write from a record: to the register it maps to; a refused
 *        write gives the record a WRITE alarm.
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
    return paras::Driver::writeInt32(index, value, error);    // keep the value
}

/** @brief Read a data block into the WAVE and VALUE parameters. */
void Driver::readBlock()
{
    for(uint32_t k = 0; k < samples_; ++k)
        block_[k] = static_cast<double>(static_cast<int32_t>(regs_->read32(reg::DATA + 4u * k)));
    setFloat64Array(P_WAVE, block_);
    setFloat64(P_VALUE, static_cast<double>(static_cast<int32_t>(regs_->read32(reg::VALUE))));
    setInt32(P_COUNT, static_cast<int32_t>(regs_->read32(reg::COUNT)));
}

/**
 * @brief Wait for the interrupt (the handler only acknowledges STATUS and
 *        signals this task), read the data block, and publish it: I/O Intr
 *        records process once per block.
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

/** @brief What the shell's driver report prints for this instance. */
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

/** @brief The factory registered for the board file's driver name. */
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
        PVA_LOG(LogLevel::ERROR, "_APPNAME_ %s: %s", instance.c_str(), why.c_str());
    }
    (void)error;
    return d;
}

} // namespace

bool registerDriver()
{
    registerSimModel();
    return paras::Driver::registerType("_APPNAME_", &makeDriver);
}

} // namespace _APPNAME_
