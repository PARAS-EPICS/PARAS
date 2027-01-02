// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVAIOCBridge.cpp
 * @brief Connects the PVA server to the IOC: gets and puts on a channel become
 *        reads and writes of the record (through IProcessVariable).
 */
#include "PVAIOCBridge.h"

/** @brief Forward to `service` (not owned; it must outlive the bridge). */
PVAIOCBridge::PVAIOCBridge(IProcessVariable& service)
    : service_(service)
{
}

/** @brief Nothing to free: the service is not owned. */
PVAIOCBridge::~PVAIOCBridge()
{
}

/** @brief Forwarded to the service's get(). */
bool PVAIOCBridge::get(const std::string& name,
                       PVSnapshot& snapshot)
{
    return service_.get(name, snapshot);
}

/** @brief Forwarded to the service's put(). */
bool PVAIOCBridge::put(const std::string& name,
                       const PVValue& value)
{
    return service_.put(name, value);
}

/** @brief Forwarded to the service's put() with an error message. */
bool PVAIOCBridge::put(const std::string& name,
                       const PVValue& value,
                       std::string& error)
{
    return service_.put(name, value, error);
}
