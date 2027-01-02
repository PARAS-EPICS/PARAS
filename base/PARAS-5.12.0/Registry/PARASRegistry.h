/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PARASRegistry.h
 * @brief A general name -> pointer registry with named tables (like EPICS's
 *        registry), used for things looked up by name at start-up.
 */
#ifndef PARAS_REGISTRY_H
#define PARAS_REGISTRY_H

#include <map>
#include <string>
#include <vector>

namespace pva { namespace osal { class IMutex; } }

/**
 * @brief Process-wide name registry, partitioned into named sub-registries
 *        ("record-support", "device-support", ...).
 *
 * Values are non-owning pointers to objects with static lifetime.
 *
 * Registration normally happens once at startup, but all operations are
 * locked so registries can also be queried safely from IOC and network
 * threads (FreeRTOS builds may start tasks before registration finishes).
 */
class PARASRegistry
{
public:
    static PARASRegistry& instance();

    /**
     * @brief Returns false for an empty name, a null value, or a duplicate
     *        name.
     */
    bool add(const std::string& registry,
             const std::string& name,
             void* value);

    /** @brief Returns 0 when not found. */
    void* find(const std::string& registry,
               const std::string& name) const;

    bool remove(const std::string& registry,
                const std::string& name);

    /** @brief All values of one sub-registry, in name order. */
    std::vector<void*> values(const std::string& registry) const;

    /** @brief All names of one sub-registry, sorted. */
    std::vector<std::string> names(const std::string& registry) const;

private:
    typedef std::map<std::string, void*> EntryMap;
    typedef std::map<std::string, EntryMap> RegistryMap;

    PARASRegistry();
    ~PARASRegistry();

    PARASRegistry(const PARASRegistry&);
    PARASRegistry& operator=(const PARASRegistry&);

    RegistryMap registries;
    pva::osal::IMutex* mutex_;
};

#endif
