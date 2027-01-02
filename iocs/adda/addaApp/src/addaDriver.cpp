// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file addaDriver.cpp
 * @brief addaDriver: see addaDriver.h for the register map, board keys and
 *        parameters.
 *
 * Only the HAL and the OSAL are used, so the same code runs on the board
 * (zynqmp backend) and on a PC (sim backend, addaSim.cpp).
 *
 * Where to change what:
 *   registers, bits          addaDriver.h, namespace reg
 *   parameters               the constructor (addParam) and adda.db
 *   hardware set-up          init() (no waiting there) and start()
 *   what a write does        writeInt32() (add writeFloat64/writeString if needed)
 *   what one block is        readBlock()
 *   the device on a PC       addaSim.cpp
 */
#include "addaDriver.h"

#include "Hal.h"
#include "OSALMutex.h"
#include "OSALTask.h"
#include "OSALTimerEvent.h"
#include "OSALTime.h"
#include "PVALog.h"

#include <cstdio>
#include <sstream>

namespace adda {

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
      stop_(false), irqs_(0), samples_(256), pollMs_(10), timeoutMs_(1000),
      ctlLock_(pva::osal::createMutex()), settings_(), ctlTask_(0), loopMs_(1)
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
    P_DAC = addParam("DAC", Int32, true);
    P_DAC_RATE = addParam("DAC_RATE", Int32, true);
    P_DAC_RBV = addParam("DAC_RBV", Int32);
    P_DAC_BUSY = addParam("DAC_BUSY", Int32);
    P_LOOP = addParam("LOOP", Int32, true);
    P_SP = addParam("SP", Float64, true);
    P_KP = addParam("KP", Float64, true);
    P_KI = addParam("KI", Float64, true);
    P_PV = addParam("PV", Float64);
    P_OUT = addParam("OUT", Float64);
    P_ERR = addParam("ERR", Float64);
    P_PERIOD = addParam("PERIOD", Float64);
    P_JITTER = addParam("JITTER", Float64);
    P_CYCLES = addParam("CYCLES", Int32);
    P_OVERRUNS = addParam("OVERRUNS", Int32);
    P_STATS_RESET = addParam("STATS_RESET", Int32, true);
    P_TRACE = addParam("TRACE", Float64Array);

    uint64_t v = 0;
    if(device.number("samples", v) && v >= 1 && v <= 4096)
        samples_ = static_cast<uint32_t>(v);
    if(device.number("poll-ms", v) && v >= 1)
        pollMs_ = static_cast<uint32_t>(v);
    if(device.number("timeout-ms", v) && v >= 1)
        timeoutMs_ = static_cast<uint32_t>(v);
    if(device.number("loop-ms", v) && v >= 1 && v <= 1000)
        loopMs_ = static_cast<uint32_t>(v);
    block_.assign(samples_, 0.0);
}

Driver::~Driver()
{
    stop();
    delete dataReady_;
    delete ctlLock_;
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
    /* The DAC keeps its output across an IOC restart: start from what the
     * hardware holds, never write it here (bumpless). */
    setInt32(P_DAC, static_cast<int32_t>(regs_->read32(reg::DAC_SP)));
    setInt32(P_DAC_RATE, static_cast<int32_t>(regs_->read32(reg::DAC_RATE)));
    readDac();
    setInt32(P_LOOP, 0);
    setFloat64(P_SP, 0.0);
    setFloat64(P_KP, 0.5);
    setFloat64(P_KI, 20.0);
    settings_.kp = 0.5;
    settings_.ki = 20.0;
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
    task_ = pva::osal::createTask([this]() { acquisitionTask(); }, "adda", 0,
                                  pva::osal::kPriorityAcquisition);
    if(task_ == 0 || !task_->start())
    {
        error = "cannot start the acquisition task";
        return false;
    }

    /* The control loop: periodic, at the same top priority. It never
     * blocks on anything but its timer, so it cannot delay itself. */
    ctlTask_ = pva::osal::createTask([this]() { controlTask(); }, "adda-ctl", 0,
                                     pva::osal::kPriorityAcquisition);
    if(ctlTask_ == 0 || !ctlTask_->start())
    {
        error = "cannot start the control task";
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
    if(ctlTask_ != 0)
    {
        ctlTask_->join();                     // wakes within one period
        delete ctlTask_;
        ctlTask_ = 0;
    }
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
    else if(index == P_LOOP)
    {
        pva::osal::LockGuard g(*ctlLock_);
        settings_.on = value != 0;
    }
    else if(index == P_STATS_RESET)
    {
        pva::osal::LockGuard g(*ctlLock_);
        settings_.reset = value != 0;
    }
    // While the loop runs it owns the DAC: a manual write would fight it.
    else if(index == P_DAC && getInt32(P_LOOP) != 0)
    {
        error = "DAC is driven by the loop (LOOP 1)";
        return false;
    }
    else if(index == P_DAC)
    {
        if(value < -32768 || value > 32767)
        {
            error = "DAC must be -32768..32767";
            return false;
        }
        regs_->write32(reg::DAC_SP, static_cast<uint32_t>(value));
    }
    else if(index == P_DAC_RATE)
    {
        if(value < 0 || value > 1000000)
        {
            error = "DAC_RATE must be 0..1000000 counts/s";
            return false;
        }
        regs_->write32(reg::DAC_RATE, static_cast<uint32_t>(value));
    }
    // The base class stores the new value in the parameter and time-stamps it.
    return paras::Driver::writeInt32(index, value, error);    // keep the value
}

/**
 * @brief The loop's settings: range-checked, then handed to the loop under its
 *        lock (it picks them up at its next cycle).
 */
bool Driver::writeFloat64(int index, double value, std::string& error)
{
    if((index == P_KP || index == P_KI) && (value < 0.0 || value > 1000.0))
    {
        error = (index == P_KP ? "KP" : "KI") + std::string(" must be 0..1000");
        return false;
    }
    if(index == P_SP && (value < -32768.0 || value > 32767.0))
    {
        error = "SP must be -32768..32767";
        return false;
    }
    {
        pva::osal::LockGuard g(*ctlLock_);
        if(index == P_SP) settings_.sp = value;
        else if(index == P_KP) settings_.kp = value;
        else if(index == P_KI) settings_.ki = value;
    }
    return paras::Driver::writeFloat64(index, value, error);
}

/* The PI loop. Each cycle: wait for the timer, copy the settings (short
 * lock), read the ADC, compute, write the DAC. Every 100 ms: set the
 * parameters and publish, so records see 10 Hz while the loop runs at
 * 1/loop-ms. No allocation, no I/O and no long lock inside the cycle. */
/**
 * @brief A PI (proportional-integral) controller:
 *     err = SP - PV                 how far the measurement is from the setpoint
 *     integral += KI * err * ts     the I part accumulates the error over time
 *     out = KP * err + integral     the P part reacts to the error now
 * "Bumpless": when the loop is switched on, the integral starts at the
 * DAC's present value, so the output does not jump.
 * "Anti-windup": while the output is at its limit the integral is held,
 * or it would grow without bound and overshoot when the error reverses.
 * The timing statistics (mean period, jitter, overruns) show whether the
 * task keeps its period: the point of running it at acquisition priority.
 */
void Driver::controlTask()
{
    pva::osal::ITimerEvent* timer = pva::osal::createTimerEvent();
    if(timer == 0 || !timer->start(loopMs_, true))
        return;
    const double period = loopMs_ * 1000.0;            // us
    const double ts = loopMs_ / 1000.0;                // s
    const int publishEvery = static_cast<int>(100 / loopMs_ > 0 ? 100 / loopMs_ : 1);
    double integral = 0, pv = 0, out = 0, err = 0, sumDt = 0, maxJitter = 0;
    int32_t cycles = 0, overruns = 0, n = 0, sinceStats = 0;
    bool wasOn = false;
    uint64_t last = 0;
    // Allocated before the loop: allocating memory inside a real-time cycle
    // can take an unpredictable time.
    std::vector<double> ring(1000, 0.0), trace(1000, 0.0);   // allocated once, before the loop
    std::size_t head = 0;

    while(!stop_.load() && timer->wait())
    {
        const uint64_t now = pva::osal::monotonicMicroseconds();
        Settings s;
        {
            pva::osal::LockGuard g(*ctlLock_);
            s = settings_;
            settings_.reset = false;
        }
        if(s.reset)
        {
            sumDt = 0; maxJitter = 0; cycles = 0; overruns = 0; sinceStats = 0; last = 0;
        }
        if(last != 0)
        {
            const double dt = static_cast<double>(now - last);
            sumDt += dt;
            ++sinceStats;
            const double jitter = dt > period ? dt - period : period - dt;
            if(jitter > maxJitter)
                maxJitter = jitter;
            if(dt > 1.5 * period)                      // the timer skipped a period
                overruns += static_cast<int32_t>(dt / period + 0.5) - 1;
        }
        last = now;
        ++cycles;

        const int32_t gain = static_cast<int32_t>(regs_->read32(reg::GAIN));
        pv = static_cast<double>(static_cast<int32_t>(regs_->read32(reg::ADC_IN))) / (gain > 0 ? gain : 1);
        if(s.on)
        {
            if(!wasOn)                                 // bumpless: start from the DAC
                integral = static_cast<double>(static_cast<int32_t>(regs_->read32(reg::DAC_SP)));
            err = s.sp - pv;
            const double next = integral + s.ki * err * ts;
            out = s.kp * err + next;
            if(out > 32767.0) out = 32767.0;
            else if(out < -32768.0) out = -32768.0;
            else integral = next;                      // anti-windup: hold while saturated
            regs_->write32(reg::DAC_SP, static_cast<uint32_t>(static_cast<int32_t>(out)));
        }
        wasOn = s.on;
        ring[head] = pv;
        head = (head + 1) % ring.size();

        if(++n >= publishEvery)
        {
            n = 0;
            setFloat64(P_PV, pv);
            setFloat64(P_OUT, s.on ? out : static_cast<double>(static_cast<int32_t>(regs_->read32(reg::DAC_SP))));
            setFloat64(P_ERR, s.on ? err : 0.0);
            if(s.on)
                setInt32(P_DAC, static_cast<int32_t>(out));
            setFloat64(P_PERIOD, sinceStats > 0 ? sumDt / sinceStats : 0.0);
            setFloat64(P_JITTER, maxJitter);
            setInt32(P_CYCLES, cycles);
            setInt32(P_OVERRUNS, overruns);
            for(std::size_t k = 0; k < ring.size(); ++k)        // oldest first
                trace[k] = ring[(head + k) % ring.size()];
            setFloat64Array(P_TRACE, trace);
            publish();
        }
    }
    timer->stop();
    delete timer;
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
 * @brief The DAC readback and busy bit; true if either changed (the caller
 *        publishes).
 */
bool Driver::readDac()
{
    const int32_t rb = static_cast<int32_t>(regs_->read32(reg::DAC_RB));
    const int32_t busy = (regs_->read32(reg::STATUS) & reg::STATUS_DAC_BUSY) != 0 ? 1 : 0;
    bool changed = false;
    if(rb != getInt32(P_DAC_RBV) || !snapshotDefined(P_DAC_RBV))
        setInt32(P_DAC_RBV, rb), changed = true;
    if(busy != getInt32(P_DAC_BUSY) || !snapshotDefined(P_DAC_BUSY))
        setInt32(P_DAC_BUSY, busy), changed = true;
    return changed;
}

/** @brief True when parameter `index` has been set at least once. */
bool Driver::snapshotDefined(int index) const
{
    Snapshot s;
    return snapshot(index, s) && s.defined;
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

        const bool dacMoved = readDac();              // every pass: at most 100 ms old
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
        if(dacMoved)
            publish();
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
 * @brief The factory: the IOC calls it for each "driver = adda \<instance>"
 *        line of the board file.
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
        PVA_LOG(LogLevel::ERROR, "adda %s: %s", instance.c_str(), why.c_str());
    }
    (void)error;
    return d;
}

} // namespace

bool registerDriver()
{
    registerSimModel();
    return paras::Driver::registerType("adda", &makeDriver);
}

} // namespace adda
