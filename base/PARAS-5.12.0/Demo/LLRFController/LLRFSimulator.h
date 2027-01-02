/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_LLRF_SIMULATOR_H
#define PARAS_LLRF_SIMULATOR_H
/**
 * @file LLRFSimulator.h
 * @brief A simulated LLRF controller: the "FPGA" for the tutorial
 *        (LLRFDriver.h).
 *
 * One task plays the hardware. Every 10 ms (100 frames/s) it
 *   1. advances a simple cavity model by 10 ms,
 *   2. writes the four waveforms of the new frame (as a capture engine's
 *      DMA would) and publishes it as the newest frame,
 *   3. raises the frame interrupt: calls the driver's interrupt handler,
 *      exactly as a board's ISR would call it.
 * Everything uses the OSAL (task, timer, mutex, clock), so the simulator
 * runs wherever PARAS runs; on a board the same handler is called from the
 * real ISR instead.
 *
 * The cavity model (all in the "FPGA"):
 *   - Microphonics detune the cavity: 150 Hz + 30 Hz at 1 Hz + a slow
 *     random walk. DETUNE_SP is the tuner's correction; DETUNE_RB is what is
 *     left. Half bandwidth 100 Hz.
 *   - RF_ON drives the cavity. Open loop (CTRL_ENABLE 0) the field is the
 *     setpoint reduced by the detuning, and its phase is pulled by it.
 *     Closed loop (CTRL_ENABLE 1) the FPGA feedback holds the field at the
 *     setpoint by raising the forward power, up to 5 kW; past that it
 *     cannot, and LOCKED drops.
 *   - The field fills with a 50 ms time constant.
 *   - Forward power 1 kW at 100 % field in a tuned cavity; reflected power
 *     grows with detuning. Reflected above half the forward power (over
 *     50 W) for 30 ms trips the INTERLOCK: RF off until FAULT_RESET.
 *   - The measurement chain adds a -37 deg cable phase: PHASE_ROTATION
 *     37 deg compensates it (the phase readback then matches the setpoint).
 */
#include "LLRFDriver.h"

#include "OSALAtomic.h"
#include "OSALMutex.h"
#include "OSALTask.h"
#include "OSALTimerEvent.h"

namespace llrf {

/**
 * @brief A simulated LLRF controller: a cavity model driven by the registers,
 *        100 frames per second from a timer task.
 */
class Simulator : public Driver
{
public:
    explicit Simulator(const std::string& name);
    ~Simulator();

    /** @brief "simulated LLRF controller \<name>". */
    const char* description() const { return description_.c_str(); }
    void setInterruptHandler(InterruptHandler handler, void* arg);
    bool start(std::string& error);
    bool readRegister(Register reg, int32_t& value);
    bool writeRegister(Register reg, int32_t value);
    bool latestFrame(Frame& frame);

private:
    Simulator(const Simulator&);
    Simulator& operator=(const Simulator&);

    void run();                       ///< the "FPGA" task
    void step(double dt);             ///< advance the cavity model (under mutex_)
    void synthesize(Frame& f);        ///< write the four waveforms (under mutex_)

    std::string description_;
    InterruptHandler handler_;
    void* handlerArg_;
    pva::osal::IMutex* mutex_;        ///< registers, model and the newest frame
    pva::osal::ITimerEvent* timer_;
    pva::osal::ITask* task_;
    pva::osal::Atomic<bool> running_;

    int32_t regs_[REG_COUNT];
    Frame* newest_;                   ///< published frame
    Frame* work_;                     ///< frame being written
    bool taken_;                      ///< newest_ copied by latestFrame() since published

    /** @brief Cavity model state. */
    double time_;                     ///< s since start
    double field_;                    ///< % of full field
    double phase_;                    ///< deg, true cavity phase
    double walk_;                     ///< Hz, random-walk part of the detuning
    double fwdW_, reflW_;
    int reflHighFrames_;
    uint32_t noise_;                  ///< noise generator state
};

} // namespace llrf

#endif
