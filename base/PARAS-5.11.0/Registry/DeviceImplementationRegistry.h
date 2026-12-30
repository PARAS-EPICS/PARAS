/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_DEVICE_IMPLEMENTATION_REGISTRY_H
#define PARAS_DEVICE_IMPLEMENTATION_REGISTRY_H

#include <string>
class DeviceSupport;

/* Maps compiled implementation names (for example devAiSoft) to instances.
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
