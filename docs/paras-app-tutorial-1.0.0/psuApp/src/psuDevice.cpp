// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file psuDevice.cpp
 * @brief psuDevice: simulated device (see psuDevice.h).
 *
 * Replace with the real I/O.
 */
#include "psuDevice.h"

#include "OSALMutex.h"
#include "OSALTime.h"

#include <cmath>

namespace psu {

/** @brief A device named `name`. */
Device::Device(const std::string& name)
    : name_(name),
      lock_(pva::osal::createMutex())
{
}

/** @brief Frees the mutex. */
Device::~Device()
{
    delete lock_;
}

/**
 * @brief Several records (on different scan tasks) may use the same device at
 *        once: the mutex makes each access whole.
 */
bool Device::read(const std::string& channel, double& value)
{
    pva::osal::LockGuard guard(*lock_);
    /* "<X>_RB" reads back the setpoint of "<X>" with a 0.1 % ripple. */
    std::string base = channel;
    if(base.size() > 3 && base.compare(base.size() - 3, 3, "_RB") == 0)
        base.erase(base.size() - 3);
    const double t = static_cast<double>(pva::osal::monotonicMilliseconds()) / 1000.0;
    const double setpoint = setpoints_[base];
    value = setpoint * (1.0 + 0.001 * std::sin(t));
    return true;
}

bool Device::write(const std::string& channel, double value)
{
    pva::osal::LockGuard guard(*lock_);
    setpoints_[channel] = value;
    return true;
}

/**
 * @brief Every record link naming "dev1" gets the same Device object: a map
 *        from name to device, created on first use and kept for the life of the
 *        IOC.
 */
Device* findDevice(const std::string& name)
{
    static pva::osal::IMutex* lock = pva::osal::createMutex();
    static std::map<std::string, Device*> devices;     // live for the process
    pva::osal::LockGuard guard(*lock);
    Device*& d = devices[name];
    if(d == nullptr)
        d = new Device(name);
    return d;
}

} // namespace psu
