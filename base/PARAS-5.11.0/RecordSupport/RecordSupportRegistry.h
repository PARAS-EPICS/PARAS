/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_RECORD_SUPPORT_REGISTRY_H
#define PARAS_RECORD_SUPPORT_REGISTRY_H

#include <string>
#include <vector>

class RecordSupport;

class RecordSupportRegistry
{
public:

    static bool registerSupport(const std::string& recordType,
                                RecordSupport* support);

    static RecordSupport* find(const std::string& recordType);

    /* Every registered record support, each once. */
    static std::vector<RecordSupport*> all();
};

#endif
