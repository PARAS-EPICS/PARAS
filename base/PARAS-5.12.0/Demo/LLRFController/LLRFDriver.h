/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_LLRF_DRIVER_H
#define PARAS_LLRF_DRIVER_H
/**
 * @file LLRFDriver.h
 * @brief LLRF controller driver interface (PARAS tutorial part 3, README.md).
 *
 * The layer between PARAS device support (DevLLRF) and the hardware. A real
 * system implements it for its FPGA (register bus, DMA buffers, interrupt);
 * this tutorial ships one implementation, a simulated controller
 * (LLRFSimulator), so the same device support and database run unchanged
 * on Linux, on the RTOS simulators and on a board.
 *
 * The driver owns the hardware view; it knows nothing about records:
 *
 *   registers   integer engineering encodings (milli-percent, milli-degree,
 *               milliwatt, Hz, 0/1, counters); the records scale them
 *   frames      one coherent acquisition of four channels x 4096 int16
 *               samples (pickup, forward, reflected, reference), as the
 *               FPGA's capture engine leaves it in its DMA buffer
 *   interrupt   one per frame; the driver calls the handler set with
 *               setInterruptHandler() in interrupt context (on an RTOS, the
 *               ISR): the handler may only do ISR-safe things (osal::Atomic
 *               stores, IEvent::signalFromIsr()), never copy a frame or
 *               process a record
 *
 * The FPGA keeps the RF feedback loop; nothing here is in that loop.
 */
#include <cstdint>
#include <string>

namespace llrf {

/**
 * @brief Register identifiers (the ABI of the design package, not bus
 *        addresses).
 */
enum Register
{
    REG_CTRL_ENABLE = 1,     ///< 0/1  RF feedback (closed loop) enabled
    REG_RF_ON,               ///< 0/1  RF drive on
    REG_FAULT_RESET,         ///< write 1: clear latched faults (a pulse; reads 0)
    REG_AMPL_SP,             ///< milli-percent of full field
    REG_PHASE_SP,            ///< milli-degree
    REG_PHASE_ROTATION,      ///< milli-degree, added to the measured phase
    REG_DETUNE_SP,           ///< Hz, detuning correction (tuner / piezo)
    REG_AMPL_RB,             ///< milli-percent
    REG_PHASE_RB,            ///< milli-degree
    REG_FWD_POWER,           ///< milliwatt
    REG_REFL_POWER,          ///< milliwatt
    REG_PICKUP_POWER,        ///< milliwatt
    REG_DETUNE_RB,           ///< Hz, residual detuning
    REG_LOCKED,              ///< 0/1
    REG_INTERLOCK,           ///< 0/1, latched until FAULT_RESET
    REG_FPGA_VERSION,
    REG_HEARTBEAT,           ///< increments every frame
    REG_ACQ_SEQUENCE,        ///< sequence of the newest frame (low 31 bits)
    REG_IRQ_COUNT,
    REG_BUFFER_OVERRUNS,     ///< frames replaced before the driver's reader took them
    REG_COUNT
};

/** @brief "AMPL_SP" -> REG_AMPL_SP; false for an unknown name. */
bool registerFromName(const std::string& name, Register& reg);
const char* registerName(Register reg);
/** @brief Writable from the IOC (the allowlist). */
bool registerWritable(Register reg);

/**
 * @brief The four RF signals of a frame: pickup, forward, reflected and
 *        reference.
 */
enum Channel { CH_PICKUP = 0, CH_FORWARD, CH_REFLECTED, CH_REFERENCE, CH_COUNT };
bool channelFromName(const std::string& name, Channel& ch);

const unsigned kSamples = 4096;      ///< per channel per frame
const unsigned kFrameHz = 100;       ///< frames (interrupts) per second

/**
 * @brief One frame: sequence number, interrupt time and the samples of every
 *        channel.
 */
struct Frame
{
    uint64_t sequence;               ///< increments by one per frame
    uint64_t irqMicros;              ///< osal::monotonicMicroseconds() at the interrupt
    int16_t samples[CH_COUNT][kSamples];
    /** @brief An empty frame. */
    Frame() : sequence(0), irqMicros(0) {}
};

/**
 * @brief An LLRF controller: registers, one frame per interrupt, and an
 *        interrupt handler.
 */
class Driver
{
public:
    /** @brief Called once per frame in interrupt context; must be ISR-safe. */
    typedef void (*InterruptHandler)(void* arg, uint64_t sequence, uint64_t irqMicros);

    /** @brief Stops acquisition. */
    virtual ~Driver() {}
    /** @brief What the controller is, for reports. */
    virtual const char* description() const = 0;

    /** @brief Set before start(). */
    virtual void setInterruptHandler(InterruptHandler handler, void* arg) = 0;
    /** @brief Start acquisition (frames and interrupts). */
    virtual bool start(std::string& error) = 0;

    /**
     * @brief Read register `reg`.
     *
     * @return false for an unknown register
     */
    virtual bool readRegister(Register reg, int32_t& value) = 0;
    /**
     * @brief Write register `reg`.
     *
     * @return false for a read-only or unknown register
     */
    virtual bool writeRegister(Register reg, int32_t value) = 0;

    /**
     * @brief Copy the newest complete frame (task context).
     *
     * False before the first frame.
     */
    virtual bool latestFrame(Frame& frame) = 0;
};

/**
 * @brief The driver for a link's device field: "sim" (or "sim:\<name>" for
 *        several simulated controllers) creates an LLRFSimulator.
 *
 * A board adds its own driver here (e.g. "fpga0"). Null with `error` for an
 * unknown device.
 */
Driver* createDriver(const std::string& device, std::string& error);

} // namespace llrf

#endif
