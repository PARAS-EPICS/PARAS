// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DeviceImplementationRegistry.cpp
 * @brief Device support implementations by their code name ("devBpmSim"), as
 *        registered by the core and by modules; the .dbd device() lines refer
 *        to these names.
 */
#include "DeviceImplementationRegistry.h"
#include "DeviceSupport.h"
#include "PARASRegistry.h"
#include "PARASRegistryTypes.h"

namespace {
const char* const kRegistryName = "device-implementations";
}

/**
 * @brief Register `implementation` under its code name.
 *
 * @return false for an empty name, a null implementation or a duplicate
 */
bool DeviceImplementationRegistry::registerImplementation(
        const std::string& name, DeviceSupport* implementation)
{
    if(name.empty() || implementation == 0)
        return false;
    return PARASRegistry::instance().add(
        kRegistryName, name, static_cast<void*>(implementation));
}

/** @brief The implementation with this code name, or null. */
DeviceSupport* DeviceImplementationRegistry::find(const std::string& name)
{
    return static_cast<DeviceSupport*>(
        PARASRegistry::instance().find(kRegistryName, name));
}
