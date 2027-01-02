// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVARpc.cpp
 * @brief RPC services by channel name: a module registers a handler; a client's
 *        pvcall on that name reaches it (the archiver's retrieval does this).
 */
#include "PVARpc.h"
#include "PVAWire.h"
#include "Registry/PARASRegistry.h"

#include <algorithm>

const char* const PVA_SERVER_CHANNEL = "server";

namespace {
const char* const REGISTRY = "rpc-service";
}

bool RpcServiceRegistry::registerService(const std::string& channelName, IRpcService* service)
{
    if(channelName.empty() || channelName == PVA_SERVER_CHANNEL || service == 0)
        return false;
    return PARASRegistry::instance().add(REGISTRY, channelName, service);
}

bool RpcServiceRegistry::unregisterService(const std::string& channelName)
{
    return PARASRegistry::instance().remove(REGISTRY, channelName);
}

IRpcService* RpcServiceRegistry::find(const std::string& channelName)
{
    return static_cast<IRpcService*>(PARASRegistry::instance().find(REGISTRY, channelName));
}

std::vector<std::string> RpcServiceRegistry::names()
{
    return PARASRegistry::instance().names(REGISTRY);
}

bool rpcArgument(const PVValue& arguments, const std::string& name, std::string& value)
{
    const PVValue::Node* node = arguments.find("query." + name);
    if(node == 0)
        node = arguments.find(name);
    if(node == 0)
        return false;
    value = pvawire::nodeText(*node);
    return true;
}

void rpcResultDouble(double value, TypeDef& type, PVValue& result)
{
    type = TypeDef(Struct, "epics:nt/NTScalar:1.0");
    type.addField(type.root(), Float64, "value");
    type.assignOffsets();
    result = PVValue();
    result.setFloat64("value", value);
}

void rpcResultString(const std::string& value, TypeDef& type, PVValue& result)
{
    type = TypeDef(Struct, "epics:nt/NTScalar:1.0");
    type.addField(type.root(), String, "value");
    type.assignOffsets();
    result = PVValue();
    result.setString("value", value);
}

void rpcResultStringArray(const std::vector<std::string>& value, TypeDef& type, PVValue& result)
{
    type = TypeDef(Struct, "epics:nt/NTScalarArray:1.0");
    type.addField(type.root(), StringArray, "value");
    type.assignOffsets();
    result = PVValue();
    result.setStringArray("value", value);
}
