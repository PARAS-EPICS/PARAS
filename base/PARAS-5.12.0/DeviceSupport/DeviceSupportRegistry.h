/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DeviceSupportRegistry.h
 * @brief The key is "\<record type>:\<DTYP>": record(ai) with DTYP "Soft
 *        Channel" and record(ao) with DTYP "Soft Channel" find different
 *        objects.
 */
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
/**
 * @brief The key is "\<record type>:\<DTYP>": record(ai) with DTYP "Soft
 *        Channel" and record(ao) with DTYP "Soft Channel" find different
 *        objects.
 *
 * The entries come from the .dbd device() lines (dbLoadDatabase, or the text a
 * module gives with module.dbd).
 */
class DeviceSupportRegistry
{
public:
    static bool registerSupport(const std::string& recordType,
                                const std::string& deviceType,
                                DeviceSupport* support);

    /**
     * @brief Remove one mapping.
     *
     * Used to roll back a partially applied DBD load.
     */
    static bool unregisterSupport(const std::string& recordType,
                                  const std::string& deviceType);

    static DeviceSupport* find(const std::string& recordType,
                               const std::string& deviceType);

    /**
     * @brief Every device support that has at least one DBD mapping, each once
     *        (one implementation may serve several record type + DTYP pairs).
     */
    static std::vector<DeviceSupport*> all();

private:
    static std::string makeKey(const std::string& recordType,
                               const std::string& deviceType);
};

#endif
