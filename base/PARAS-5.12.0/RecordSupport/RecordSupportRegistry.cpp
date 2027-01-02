// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file RecordSupportRegistry.cpp
 * @brief The table of record supports by record type name
 *        (RecordSupportRegistry.h).
 */
#include "RecordSupportRegistry.h"

#include "RecordSupport.h"
#include "PARASRegistry.h"
#include "PARASRegistryTypes.h"

/**
 * @brief Register `support` for record type `recordType`.
 *
 * @return false when the type is taken
 */
bool RecordSupportRegistry::registerSupport(
        const std::string& recordType,
        RecordSupport* support)
{
    return PARASRegistry::instance().add(
        PARAS_REGISTRY_RECORD_SUPPORT,
        recordType,
        static_cast<void*>(support));
}

/** @brief The record support for `recordType`, or null. */
RecordSupport* RecordSupportRegistry::find(
        const std::string& recordType)
{
    return static_cast<RecordSupport*>(
        PARASRegistry::instance().find(
            PARAS_REGISTRY_RECORD_SUPPORT,
            recordType));
}

/** @brief Every registered record support (their init runs at iocInit). */
std::vector<RecordSupport*> RecordSupportRegistry::all()
{
    std::vector<RecordSupport*> result;
    const std::vector<void*> values =
        PARASRegistry::instance().values(PARAS_REGISTRY_RECORD_SUPPORT);
    for(std::size_t i = 0; i < values.size(); ++i)
    {
        RecordSupport* support = static_cast<RecordSupport*>(values[i]);
        bool seen = false;
        for(std::size_t j = 0; j < result.size(); ++j)
            seen = seen || result[j] == support;
        if(!seen)
            result.push_back(support);
    }
    return result;
}
