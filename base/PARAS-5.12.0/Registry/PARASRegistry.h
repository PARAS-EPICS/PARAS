/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_REGISTRY_H
#define PARAS_REGISTRY_H

#include <map>
#include <string>
#include <vector>

namespace pva { namespace osal { class IMutex; } }

/*
 * Process-wide name registry, partitioned into named sub-registries
 * ("record-support", "device-support", ...). Values are non-owning
 * pointers to objects with static lifetime.
 *
 * Registration normally happens once at startup, but all operations are
 * locked so registries can also be queried safely from IOC and network
 * threads (FreeRTOS builds may start tasks before registration finishes).
 */
class PARASRegistry
{
public:
    static PARASRegistry& instance();

    /* Returns false for an empty name, a null value, or a duplicate name. */
    bool add(const std::string& registry,
             const std::string& name,
             void* value);

    /* Returns 0 when not found. */
    void* find(const std::string& registry,
               const std::string& name) const;

    bool remove(const std::string& registry,
                const std::string& name);

    /* All values of one sub-registry, in name order. */
    std::vector<void*> values(const std::string& registry) const;

    /* All names of one sub-registry, sorted. */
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
