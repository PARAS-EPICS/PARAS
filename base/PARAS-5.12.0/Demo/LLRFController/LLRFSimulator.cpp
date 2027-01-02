// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file LLRFSimulator.cpp
 * @brief Simulated LLRF controller: see LLRFSimulator.h for the model.
 */
#include "LLRFSimulator.h"
#include "LLRFNetDriver.h"

#include "OSALTime.h"

#include <cmath>
#include <cstring>

namespace llrf {

namespace {

const double kPi = 3.14159265358979323846;
const double kHalfBandwidthHz = 100.0;
const double kFillTimeS = 0.05;
const double kNominalFwdW = 1000.0;     ///< at 100 % field, tuned
const double kMaxFwdW = 5000.0;
const double kCablePhaseDeg = -37.0;
const double kFullScaleCounts = 30000.0;
const unsigned kIfPeriodSamples = 64;   ///< IF: 64 cycles per 4096-sample frame

/** @brief The "hardware" outranks every IOC task, as a real FPGA does. */
const int kFpgaTaskPriority = pva::osal::kPriorityAcquisition + 5;

/** @brief An angle in degrees folded into (-180, 180]. */
double wrapDeg(double d)
{
    while(d > 180.0) d -= 360.0;
    while(d <= -180.0) d += 360.0;
    return d;
}

} // namespace

/* ---- Names (LLRFDriver.h) -------------------------------------------- */

namespace {

const char* const kRegisterNames[REG_COUNT] = {
    "", "CTRL_ENABLE", "RF_ON", "FAULT_RESET", "AMPL_SP", "PHASE_SP", "PHASE_ROTATION", "DETUNE_SP",
    "AMPL_RB", "PHASE_RB", "FWD_POWER", "REFL_POWER", "PICKUP_POWER", "DETUNE_RB", "LOCKED",
    "INTERLOCK", "FPGA_VERSION", "HEARTBEAT", "ACQ_SEQUENCE", "IRQ_COUNT", "BUFFER_OVERRUNS" };

const char* const kChannelNames[CH_COUNT] = { "pickup", "forward", "reflected", "reference" };

} // namespace

bool registerFromName(const std::string& name, Register& reg)
{
    for(int r = 1; r < REG_COUNT; ++r)
        if(name == kRegisterNames[r])
        {
            reg = static_cast<Register>(r);
            return true;
        }
    return false;
}

/** @brief The register's name, or "?". */
const char* registerName(Register reg)
{
    return reg > 0 && reg < REG_COUNT ? kRegisterNames[reg] : "?";
}

bool registerWritable(Register reg)
{
    return reg >= REG_CTRL_ENABLE && reg <= REG_DETUNE_SP;
}

/**
 * @brief The channel named `name` (pickup, forward, reflected, reference).
 *
 * @return false for another name
 */
bool channelFromName(const std::string& name, Channel& ch)
{
    for(int c = 0; c < CH_COUNT; ++c)
        if(name == kChannelNames[c])
        {
            ch = static_cast<Channel>(c);
            return true;
        }
    return false;
}

/**
 * @brief The driver for a link's device name: "sim" or "sim:\<name>" (this
 *        simulator), "net" or "net:\<address>:\<port>" (NetDriver).
 *
 * A board adds its FPGA device here.
 */
Driver* createDriver(const std::string& device, std::string& error)
{
    if(device == "sim" || device.compare(0, 4, "sim:") == 0)
        return new Simulator(device);
    /* An external controller model over TCP (tools/llrf_cavity_sim.py --serve). */
    if(device == "net" || device.compare(0, 4, "net:") == 0)
    {
        std::string host;
        uint16_t port;
        if(!NetDriver::parseDevice(device, host, port, error))
            return 0;
        return new NetDriver(device);
    }
    /* A board's driver is created here, e.g.:
     *   if(device == "fpga0") return new ZynqLLRF(0x43C00000, XPAR_FABRIC_LLRF_IRQ_INTR);  */
    error = "unknown LLRF device '" + device + "' (this build knows 'sim', 'sim:<name>', 'net' and 'net:<address>:<port>')";
    return 0;
}

/* ---- Simulator ----------------------------------------------------- */

/**
 * @brief A simulated controller `name`: 50 % amplitude setpoint, FPGA version
 *        1.3, not started.
 */
Simulator::Simulator(const std::string& name)
    : description_("simulated LLRF controller " + name),
      handler_(0), handlerArg_(0),
      mutex_(pva::osal::createMutex()),
      timer_(pva::osal::createTimerEvent()),
      task_(0),
      running_(false),
      newest_(new Frame()), work_(new Frame()), taken_(true),
      time_(0), field_(0), phase_(0), walk_(0), fwdW_(0), reflW_(0), reflHighFrames_(0),
      noise_(12345u)
{
    std::memset(regs_, 0, sizeof regs_);
    regs_[REG_AMPL_SP] = 50000;          // 50 %
    regs_[REG_FPGA_VERSION] = 0x0103;    // "1.3"
}

/** @brief Stop and join the simulation task, then its timer. */
Simulator::~Simulator()
{
    running_ = false;
    if(task_ != 0)
    {
        task_->join();
        delete task_;
    }
    if(timer_ != 0)
        timer_->stop();
    delete timer_;
    delete newest_;
    delete work_;
    delete mutex_;
}

void Simulator::setInterruptHandler(InterruptHandler handler, void* arg)
{
    handler_ = handler;
    handlerArg_ = arg;
}

/**
 * @brief Start the simulation task ("LLRFSimFPGA", playing the FPGA): it steps
 *        the cavity model and raises the frame interrupt.
 */
bool Simulator::start(std::string& error)
{
    if(running_)
        return true;
    if(mutex_ == 0 || timer_ == 0 || !timer_->start(1000 / kFrameHz, true))
    {
        error = "cannot create the simulator's timer";
        return false;
    }
    running_ = true;
    task_ = pva::osal::createTask([this]() { run(); }, "LLRFSimFPGA", 0, kFpgaTaskPriority);
    if(task_ == 0 || !task_->start())
    {
        running_ = false;
        error = "cannot start the simulator's task";
        return false;
    }
    return true;
}

/** @brief A register's current value (FAULT_RESET always reads 0). */
bool Simulator::readRegister(Register reg, int32_t& value)
{
    if(reg <= 0 || reg >= REG_COUNT)
        return false;
    pva::osal::LockGuard g(*mutex_);
    value = reg == REG_FAULT_RESET ? 0 : regs_[reg];
    return true;
}

/**
 * @brief A setpoint write.
 *
 * Read-only registers are refused; FAULT_RESET is a pulse that clears a latched
 * interlock and reads back 0.
 */
bool Simulator::writeRegister(Register reg, int32_t value)
{
    if(!registerWritable(reg))
        return false;
    pva::osal::LockGuard g(*mutex_);
    if(reg == REG_FAULT_RESET)
    {
        /* A pulse: clears the latched interlock, stays 0. */
        if(value != 0)
        {
            regs_[REG_INTERLOCK] = 0;
            reflHighFrames_ = 0;
        }
        return true;
    }
    if(reg == REG_CTRL_ENABLE || reg == REG_RF_ON)
        value = value != 0;
    regs_[reg] = value;
    return true;
}

bool Simulator::latestFrame(Frame& frame)
{
    pva::osal::LockGuard g(*mutex_);
    if(newest_->sequence == 0)
        return false;
    std::memcpy(&frame, newest_, sizeof(Frame));
    taken_ = true;
    return true;
}

/** @brief The "FPGA": one frame per timer tick, then its interrupt. */
void Simulator::run()
{
    const double dt = 1.0 / kFrameHz;
    while(running_)
    {
        if(!timer_->wait() || !running_)
            break;
        uint64_t sequence, irqMicros;
        {
            pva::osal::LockGuard g(*mutex_);
            step(dt);
            synthesize(*work_);
            work_->sequence = newest_->sequence + 1;
            if(!taken_)
                ++regs_[REG_BUFFER_OVERRUNS];    // the reader missed the previous frame
            Frame* published = work_;            // publish: swap the buffers
            work_ = newest_;
            newest_ = published;
            taken_ = false;
            sequence = newest_->sequence;
            ++regs_[REG_HEARTBEAT];
            ++regs_[REG_IRQ_COUNT];
            regs_[REG_ACQ_SEQUENCE] = static_cast<int32_t>(sequence & 0x7FFFFFFF);
            irqMicros = pva::osal::monotonicMicroseconds();   // the interrupt's time
            newest_->irqMicros = irqMicros;
        }
        /* The frame interrupt. On a board this is the ISR; here it runs on
         * this task, outside the mutex, like an interrupt after the DMA. */
        if(handler_ != 0)
            handler_(handlerArg_, sequence, irqMicros);
    }
}

/**
 * @brief Advance the cavity model by dt: microphonics detuning (150 Hz and 30
 *        Hz lines and a slow random walk), the feedback loop on the measured
 *        phase, first-order filling, and the interlock (reflected power above
 *        half the forward power, over 50 W, for 30 ms).
 */
void Simulator::step(double dt)
{
    time_ += dt;

    /* Microphonics: 150 Hz + 30 Hz at 1 Hz + a slow random walk. */
    noise_ = noise_ * 1664525u + 1013904223u;
    walk_ += ((static_cast<double>(noise_ >> 8) / 16777216.0) - 0.5) * 0.4;
    walk_ *= 0.999;
    const double natural = 150.0 + 30.0 * std::sin(2.0 * kPi * 1.0 * time_) + walk_;
    const double residual = natural - regs_[REG_DETUNE_SP];
    const double x = residual / kHalfBandwidthHz;
    const double detuneFactor = 1.0 / std::sqrt(1.0 + x * x);
    const double detunePhase = std::atan(x) * 180.0 / kPi;

    const bool interlocked = regs_[REG_INTERLOCK] != 0;
    const bool drive = regs_[REG_RF_ON] != 0 && !interlocked;
    const bool closedLoop = drive && regs_[REG_CTRL_ENABLE] != 0;
    const double amplSp = regs_[REG_AMPL_SP] / 1000.0;
    const double phaseSp = regs_[REG_PHASE_SP] / 1000.0;
    const double rotation = regs_[REG_PHASE_ROTATION] / 1000.0;

    double target = 0.0, targetPhase = phase_;
    bool saturated = false;
    if(closedLoop)
    {
        /* Feedback: the forward power needed for the setpoint, if available. */
        const double needW = kNominalFwdW * (amplSp / 100.0) * (amplSp / 100.0) / (detuneFactor * detuneFactor);
        fwdW_ = needW < kMaxFwdW ? needW : kMaxFwdW;
        saturated = needW > kMaxFwdW;
        target = saturated ? 100.0 * std::sqrt(kMaxFwdW / kNominalFwdW) * detuneFactor : amplSp;
        /* The loop regulates the *measured* phase (true + cable + rotation). */
        targetPhase = wrapDeg(phaseSp - kCablePhaseDeg - rotation) + (saturated ? detunePhase : detunePhase * 0.02);
    }
    else if(drive)
    {
        fwdW_ = kNominalFwdW * (amplSp / 100.0) * (amplSp / 100.0);
        target = amplSp * detuneFactor;
        targetPhase = wrapDeg(phaseSp - kCablePhaseDeg - rotation + detunePhase);
    }
    else
        fwdW_ = 0.0;

    /* Filling: first order with kFillTimeS. */
    const double a = dt / kFillTimeS;
    field_ += (target - field_) * (a > 1.0 ? 1.0 : a);
    phase_ += wrapDeg(targetPhase - phase_) * (a > 1.0 ? 1.0 : a);
    phase_ = wrapDeg(phase_);

    reflW_ = fwdW_ * (x * x / (1.0 + x * x) + 0.02);
    const double pickupW = (field_ / 100.0) * (field_ / 100.0);

    /* Interlock: reflected above half the forward power (> 50 W) for 30 ms. */
    if(fwdW_ > 50.0 && reflW_ > 0.5 * fwdW_)
        ++reflHighFrames_;
    else
        reflHighFrames_ = 0;
    if(reflHighFrames_ >= 3)
        regs_[REG_INTERLOCK] = 1;

    const double measuredPhase = wrapDeg(phase_ + kCablePhaseDeg + rotation);
    regs_[REG_AMPL_RB] = static_cast<int32_t>(std::lround(field_ * 1000.0));
    regs_[REG_PHASE_RB] = static_cast<int32_t>(std::lround(measuredPhase * 1000.0));
    regs_[REG_FWD_POWER] = static_cast<int32_t>(std::lround(fwdW_ * 1000.0));
    regs_[REG_REFL_POWER] = static_cast<int32_t>(std::lround(reflW_ * 1000.0));
    regs_[REG_PICKUP_POWER] = static_cast<int32_t>(std::lround(pickupW * 1000.0));
    regs_[REG_DETUNE_RB] = static_cast<int32_t>(std::lround(residual));
    regs_[REG_LOCKED] = closedLoop && !saturated && std::fabs(field_ - amplSp) < 0.5 &&
                        std::fabs(wrapDeg(measuredPhase - phaseSp)) < 0.5;
}

/**
 * @brief IF signals: reference at constant amplitude, the others scaled by
 *        their power (forward, reflected) or field (pickup), with their phases.
 */
void Simulator::synthesize(Frame& f)
{
    const double w = 2.0 * kPi / kIfPeriodSamples;
    const double fwdAmp = kFullScaleCounts * std::sqrt(fwdW_ / kMaxFwdW);
    const double reflAmp = kFullScaleCounts * std::sqrt(reflW_ / kMaxFwdW);
    const double pickupAmp = kFullScaleCounts * (field_ / 100.0) * 0.9;
    const double refAmp = kFullScaleCounts * 0.8;
    const double measured = (phase_ + kCablePhaseDeg + regs_[REG_PHASE_ROTATION] / 1000.0) * kPi / 180.0;
    const double fwdPhase = (phase_ - 20.0) * kPi / 180.0;
    const double reflPhase = fwdPhase + kPi;
    for(unsigned n = 0; n < kSamples; ++n)
    {
        noise_ = noise_ * 1664525u + 1013904223u;
        const double jitter = (static_cast<int>(noise_ >> 24) - 128) * 0.15;   // about +/- 20 counts
        const double t = w * n;
        f.samples[CH_REFERENCE][n] = static_cast<int16_t>(std::lround(refAmp * std::sin(t) + jitter));
        f.samples[CH_FORWARD][n]   = static_cast<int16_t>(std::lround(fwdAmp * std::sin(t + fwdPhase) + jitter));
        f.samples[CH_REFLECTED][n] = static_cast<int16_t>(std::lround(reflAmp * std::sin(t + reflPhase) + jitter));
        f.samples[CH_PICKUP][n]    = static_cast<int16_t>(std::lround(pickupAmp * std::sin(t + measured) + jitter));
    }
}

} // namespace llrf
