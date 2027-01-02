// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PARASRegistry.cpp
 * @brief A general name -> pointer registry with named tables (like EPICS's
 *        registry), used for things looked up by name at start-up.
 */
#include "PARASRegistry.h"
#include "OSAL/OSALMutex.h"

/** @brief The one registry of the process. */
PARASRegistry& PARASRegistry::instance()
{
    static PARASRegistry registry;
    return registry;
}

/** @brief An empty registry with its mutex. */
PARASRegistry::PARASRegistry()
    : mutex_(pva::osal::createMutex())
{
}

/** @brief Frees the mutex. */
PARASRegistry::~PARASRegistry()
{
    delete mutex_;
}

bool PARASRegistry::add(const std::string& registry,
                        const std::string& name,
                        void* value)
{
    if(name.empty() || value == 0)
        return false;

    pva::osal::LockGuard lock(*mutex_);
    EntryMap& entries = registries[registry];
    return entries.insert(EntryMap::value_type(name, value)).second;
}

void* PARASRegistry::find(const std::string& registry,
                          const std::string& name) const
{
    pva::osal::LockGuard lock(*mutex_);

    RegistryMap::const_iterator rit = registries.find(registry);
    if(rit == registries.end())
        return 0;

    EntryMap::const_iterator it = rit->second.find(name);
    return it == rit->second.end() ? 0 : it->second;
}

/**
 * @brief Remove `name` from table `registry`.
 *
 * @return false when it was not there
 */
bool PARASRegistry::remove(const std::string& registry,
                           const std::string& name)
{
    pva::osal::LockGuard lock(*mutex_);

    RegistryMap::iterator rit = registries.find(registry);
    if(rit == registries.end())
        return false;

    return rit->second.erase(name) != 0;
}

std::vector<void*> PARASRegistry::values(const std::string& registry) const
{
    pva::osal::LockGuard lock(*mutex_);

    std::vector<void*> result;
    RegistryMap::const_iterator rit = registries.find(registry);
    if(rit == registries.end())
        return result;

    for(EntryMap::const_iterator it = rit->second.begin();
        it != rit->second.end(); ++it)
        result.push_back(it->second);
    return result;
}

std::vector<std::string> PARASRegistry::names(const std::string& registry) const
{
    pva::osal::LockGuard lock(*mutex_);

    std::vector<std::string> result;
    RegistryMap::const_iterator rit = registries.find(registry);
    if(rit == registries.end())
        return result;

    for(EntryMap::const_iterator it = rit->second.begin();
        it != rit->second.end(); ++it)
        result.push_back(it->first);
    return result;
}
