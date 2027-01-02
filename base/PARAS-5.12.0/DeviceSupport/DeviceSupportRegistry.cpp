// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DeviceSupportRegistry.cpp
 * @brief The key is "\<record type>:\<DTYP>": record(ai) with DTYP "Soft
 *        Channel" and record(ao) with DTYP "Soft Channel" find different
 *        objects.
 *
 * Implements DeviceSupportRegistry.h.
 */
#include "DeviceSupportRegistry.h"

#include "DeviceSupport.h"
#include "PARASRegistry.h"
#include "PARASRegistryTypes.h"

/**
 * @brief The registry key for a record type and DTYP (joined by a character no
 *        name contains).
 */
std::string DeviceSupportRegistry::makeKey(
        const std::string& recordType,
        const std::string& deviceType)
{
    // The separator is not legal in record and DTYP identifiers.
    return recordType + "\x1f" + deviceType;
}

/**
 * @brief Register `support` for record type `recordType` with DTYP
 *        `deviceType`.
 *
 * @return false for empty names, a null support or a duplicate
 */
bool DeviceSupportRegistry::registerSupport(
        const std::string& recordType,
        const std::string& deviceType,
        DeviceSupport* support)
{
    if (recordType.empty() || deviceType.empty() || support == 0)
        return false;

    return PARASRegistry::instance().add(
        PARAS_REGISTRY_DEVICE_SUPPORT,
        makeKey(recordType, deviceType),
        static_cast<void*>(support));
}

bool DeviceSupportRegistry::unregisterSupport(
        const std::string& recordType,
        const std::string& deviceType)
{
    return PARASRegistry::instance().remove(
        PARAS_REGISTRY_DEVICE_SUPPORT,
        makeKey(recordType, deviceType));
}

/** @brief The device support for a record type and DTYP, or null. */
DeviceSupport* DeviceSupportRegistry::find(
        const std::string& recordType,
        const std::string& deviceType)
{
    return static_cast<DeviceSupport*>(
        PARASRegistry::instance().find(
            PARAS_REGISTRY_DEVICE_SUPPORT,
            makeKey(recordType, deviceType)));
}

/**
 * @brief Every registered device support (the IOC calls each one's init before
 *        and after the records).
 */
std::vector<DeviceSupport*> DeviceSupportRegistry::all()
{
    std::vector<DeviceSupport*> result;
    const std::vector<void*> values =
        PARASRegistry::instance().values(PARAS_REGISTRY_DEVICE_SUPPORT);
    for(std::size_t i = 0; i < values.size(); ++i)
    {
        DeviceSupport* support = static_cast<DeviceSupport*>(values[i]);
        bool seen = false;
        for(std::size_t j = 0; j < result.size(); ++j)
            seen = seen || result[j] == support;
        if(!seen)
            result.push_back(support);
    }
    return result;
}
