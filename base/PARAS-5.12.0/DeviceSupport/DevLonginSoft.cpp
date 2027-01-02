// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevLonginSoft.cpp
 * @brief longin Soft Channel: INP may be a 32-bit integer constant, the initial
 *        VAL; other input links are refused at init with an error.
 */
#include "DevLonginSoft.h"
#include "ConstantLink.h"
#include "PVRecord.h"

#include <cstdio>
#include "../PVA/PVALog.h"

long DevLonginSoft::initRecord(PVRecord& record, void* privateData)
{
    const long status = DevSoftScalar::initRecord(record, privateData);
    if(status != 0 || record.deviceInput.empty())
        return status;

    int32_t value = 0;
    if(!paras::parseConstantInt32(record.deviceInput, value))
    {
        PVA_LOG(LogLevel::ERROR,"DevLonginSoft::initRecord(%s): INP '%s' is not a 32-bit "
                    "integer constant; only CONSTANT input links are supported "
                    "(PV and hardware links are not implemented)",
                    record.name.c_str(), record.deviceInput.c_str());
        return -1;
    }

    return record.value.setInt32("value", value) ? 0 : -1;
}
