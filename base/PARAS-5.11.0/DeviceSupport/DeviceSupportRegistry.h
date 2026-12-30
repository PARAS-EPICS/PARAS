/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_DEVICE_SUPPORT_REGISTRY_H
#define PARAS_DEVICE_SUPPORT_REGISTRY_H

#include <string>
#include <vector>

class DeviceSupport;

/*
 * Device support is selected by BOTH record type and DTYP.
 * This mirrors EPICS DSET registration: the same DTYP label
 * (for example "Soft Channel") can resolve to different device
 * support implementations for ai, ao, waveform, and other records.
 */
class DeviceSupportRegistry
{
public:
    static bool registerSupport(const std::string& recordType,
                                const std::string& deviceType,
                                DeviceSupport* support);

    /* Remove one mapping. Used to roll back a partially applied DBD load. */
    static bool unregisterSupport(const std::string& recordType,
                                  const std::string& deviceType);

    static DeviceSupport* find(const std::string& recordType,
                               const std::string& deviceType);

    /* Every device support that has at least one DBD mapping, each once
     * (one implementation may serve several record type + DTYP pairs). */
    static std::vector<DeviceSupport*> all();

private:
    static std::string makeKey(const std::string& recordType,
                               const std::string& deviceType);
};

#endif
