// SPDX-License-Identifier: _LICENSE_
/**
 * @file _APPNAME_Device.h
 * @brief _APPNAME_Device: the hardware side of _APPNAME_ support (one object
 *        per device, found by name from the record links).
 *
 * This template simulates a device with named channels: an output channel
 * keeps its setpoint, and its readback follows it with a small ripple. Replace
 * the bodies of read()/write() (and open()) with the real I/O: registers
 * through the HAL, a TCP connection (OSALSocket.h), a driver (Driver.h).
 */
#ifndef _APPNAME__DEVICE_H
#define _APPNAME__DEVICE_H

#include <map>
#include <string>

namespace pva { namespace osal { class IMutex; } }

namespace _APPNAME_ {

/**
 * @brief The device of this application: replace read() and write() with the
 *        real I/O.
 */
class Device
{
public:
    explicit Device(const std::string& name);
    ~Device();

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

} // namespace _APPNAME_

#endif
