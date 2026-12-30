// SPDX-License-Identifier: LicenseRef-PARAS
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
