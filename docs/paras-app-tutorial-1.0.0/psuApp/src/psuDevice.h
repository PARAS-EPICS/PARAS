// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file psuDevice.h
 * @brief psuDevice: the hardware side of psu support (one object per device,
 *        found by name from the record links).
 *
 * This template simulates a device with named channels: an output channel
 * keeps its setpoint, and its readback follows it with a small ripple. Replace
 * the bodies of read()/write() (and open()) with the real I/O: registers
 * through the HAL, a TCP connection (OSALSocket.h), a driver (Driver.h).
 */
#ifndef psu_DEVICE_H
#define psu_DEVICE_H

#include <map>
#include <string>

namespace pva { namespace osal { class IMutex; } }

namespace psu {

/**
 * @brief Keeping the hardware access in its own class (not in the device
 *        support) means the records' code never changes when the hardware does:
 *        only read() and write() here.
 */
class Device
{
public:
    explicit Device(const std::string& name);
    ~Device();

    /** @brief The device name. */
    const std::string& name() const { return name_; }

    /**
     * @brief Read channel `channel` into `value`; false if there is no such
     *        channel or the device does not answer (the record goes to
     *        INVALID/READ).
     */
    bool read(const std::string& channel, double& value);
    /** @brief Write a setpoint; false if refused. */
    bool write(const std::string& channel, double value);

private:
    std::string name_;
    pva::osal::IMutex* lock_;
    std::map<std::string, double> setpoints_;
};

/** @brief The device called `name`, created at its first use. */
Device* findDevice(const std::string& name);

} // namespace psu

#endif
