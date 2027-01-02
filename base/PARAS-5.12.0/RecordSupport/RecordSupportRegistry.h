/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file RecordSupportRegistry.h
 * @brief The table of record supports by record type name
 *        (RecordSupportRegistry.h).
 */
#ifndef PARAS_RECORD_SUPPORT_REGISTRY_H
#define PARAS_RECORD_SUPPORT_REGISTRY_H

#include <string>
#include <vector>

class RecordSupport;

/**
 * @brief The table from record type name ("ai", "calc", "bpm") to its record
 *        support, filled at start-up by the core and by App modules
 *        (module.recordType).
 *
 * The IOC looks each record's type up here when the database is loaded.
 */
class RecordSupportRegistry
{
public:

    static bool registerSupport(const std::string& recordType,
                                RecordSupport* support);

    static RecordSupport* find(const std::string& recordType);

    /** @brief Every registered record support, each once. */
    static std::vector<RecordSupport*> all();
};

#endif
