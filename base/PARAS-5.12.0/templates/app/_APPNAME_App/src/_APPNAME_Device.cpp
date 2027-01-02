// SPDX-License-Identifier: _LICENSE_
/**
 * @file _APPNAME_Device.cpp
 * @brief _APPNAME_Device: simulated device (see _APPNAME_Device.h).
 *
 * Replace with the real I/O.
 */
#include "_APPNAME_Device.h"

#include "OSALMutex.h"
#include "OSALTime.h"

#include <cmath>

namespace _APPNAME_ {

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

} // namespace _APPNAME_
