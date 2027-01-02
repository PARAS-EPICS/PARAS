/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DeviceImplementationRegistry.h
 * @brief Device support implementations by their code name ("devBpmSim"), as
 *        registered by the core and by modules; the .dbd device() lines refer
 *        to these names.
 */
#ifndef PARAS_DEVICE_IMPLEMENTATION_REGISTRY_H
#define PARAS_DEVICE_IMPLEMENTATION_REGISTRY_H

#include <string>
class DeviceSupport;

/**
 * @brief Maps compiled implementation names (for example devAiSoft) to
 *        instances.
 *
 * The DBD file chooses how these implementations are associated with DTYP.
 */
class DeviceImplementationRegistry
{
public:
    static bool registerImplementation(const std::string& name,
                                        DeviceSupport* implementation);
    static DeviceSupport* find(const std::string& name);
};

#endif
