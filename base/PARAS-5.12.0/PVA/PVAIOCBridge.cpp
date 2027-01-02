// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVAIOCBridge.cpp
 * @brief Connects the PVA server to the IOC: gets and puts on a channel become
 *        reads and writes of the record (through IProcessVariable).
 */
#include "PVAIOCBridge.h"

PVAIOCBridge::PVAIOCBridge(IProcessVariable& service)
    : service_(service)
{
}

PVAIOCBridge::~PVAIOCBridge()
{
}

bool PVAIOCBridge::get(const std::string& name,
                       PVSnapshot& snapshot)
{
    return service_.get(name, snapshot);
}

bool PVAIOCBridge::put(const std::string& name,
                       const PVValue& value)
{
    return service_.put(name, value);
}

bool PVAIOCBridge::put(const std::string& name,
                       const PVValue& value,
                       std::string& error)
{
    return service_.put(name, value, error);
}
