/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_HAL_SIM_H
#define PARAS_HAL_SIM_H
/**
 * @file HalSim.h
 * @brief PARAS HAL, sim backend: devices are software models, so drivers run
 *        unchanged on a PC (tests, CI, development before the hardware exists).
 *
 * A board-file device is simulated by the model named in "sim.model"
 * (default: "ram", a plain register file). A model sees register reads and
 * writes, raises and lowers its interrupt lines with setLevel() (level
 * semantics, as GIC SPIs from AXI IP), schedules its own work with
 * runAfter(), and reaches DMA memory through deviceMemory().
 *
 * DMA memory is deliberately NOT cache coherent here: a DmaBuffer has a CPU
 * copy and a device copy, and only syncForDevice()/syncForCpu() move data
 * between them. A driver that forgets cache maintenance fails in sim exactly
 * as it would on the ZynqMP, instead of passing on a PC and failing on the
 * board. Bus addresses are not CPU pointers (they start at 0x10000000), so
 * passing a pointer where a bus address belongs is caught too.
 *
 * Locking: each model has a lock, held by the backend around read32(),
 * write32() and every runAfter() function, so a model needs no locking of
 * its own. Interrupt handlers run on the backend's interrupt thread
 * without any model lock (they reach the model through a Region).
 */
#include "Hal.h"

#include <functional>
#include <string>

namespace paras {
namespace hal {
namespace sim {

/**
 * @brief A simulated device: the registers a driver reads and writes on the
 *        host (Hal/HalSim.cpp calls it under the model lock).
 */
class Model
{
public:
    /** @brief Deleted by the simulator. */
    virtual ~Model() {}
    /** @brief A driver read the register at byte `offset`. */
    virtual uint32_t read32(uint32_t offset) = 0;
    /** @brief A driver wrote `value` to the register at byte `offset`. */
    virtual void write32(uint32_t offset, uint32_t value) = 0;
    /** @brief One or more lines for the board report (shell: dbior). */
    virtual std::string report() const { return std::string(); }
};

/**
 * @brief A model that also answers on an I2C bus ("i2c = \<n>" of its device):
 *        Board::i2c() of a device whose model implements this talks to it.
 *
 * The model's lock is held around the calls. Return false for a NACK.
 */
class I2cModel
{
public:
    /** @brief Deleted with its model. */
    virtual ~I2cModel() {}
    /**
     * @brief A write transfer to `address`.
     *
     * @return false for a NACK
     */
    virtual bool i2cWrite(uint8_t address, const uint8_t* data, std::size_t length) = 0;
    /**
     * @brief A read transfer from `address`.
     *
     * @return false for a NACK
     */
    virtual bool i2cRead(uint8_t address, uint8_t* data, std::size_t length) = 0;
};

typedef Model* (*ModelFactory)(const DeviceDesc& device, std::string& error);

/** @brief Make a model available as "sim.model = \<name>". */
bool registerModel(const std::string& name, ModelFactory factory);

/**
 * @brief Model services (call with the model lock held, i.e. from
 *        read32/write32 or a runAfter function).
 */
void setLevel(unsigned line, bool asserted);
/**
 * @brief Device-side bytes of a DMA buffer for [bus, bus + length); nullptr
 *        when the range is not inside one live DmaBuffer (a DMA decode error).
 */
uint8_t* deviceMemory(uint64_t bus, std::size_t length);
/**
 * @brief Run fn after delayUs on the backend thread, with the model's lock
 *        held.
 */
void runAfter(Model* model, uint32_t delayUs, const std::function<void()>& fn);

/**
 * @brief The model behind a device (after its region was created), for tests.
 */
Model* modelOf(const std::string& device);

/**
 * @brief Wait until no runAfter work is due and no enabled interrupt is pending
 *        (tests).
 *
 * False on timeout.
 */
bool idle(uint32_t timeoutMs);

} // namespace sim
} // namespace hal
} // namespace paras

#endif // PARAS_HAL_SIM_H
