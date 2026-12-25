// SPDX-License-Identifier: LicenseRef-PARAS
#include "DeviceImplementationRegistry.h"
#include "DeviceSupport.h"
#include "PARASRegistry.h"
#include "PARASRegistryTypes.h"

namespace {
const char* const kRegistryName = "device-implementations";
}

bool DeviceImplementationRegistry::registerImplementation(
        const std::string& name, DeviceSupport* implementation)
{
    if(name.empty() || implementation == 0)
        return false;
    return PARASRegistry::instance().add(
        kRegistryName, name, static_cast<void*>(implementation));
}

DeviceSupport* DeviceImplementationRegistry::find(const std::string& name)
{
    return static_cast<DeviceSupport*>(
        PARASRegistry::instance().find(kRegistryName, name));
}
