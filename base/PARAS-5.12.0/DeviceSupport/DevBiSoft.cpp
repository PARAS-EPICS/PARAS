// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevBiSoft.cpp
 * @brief bi Soft Channel: as in EPICS, INP may be a constant (0 or 1) giving
 *        the initial state; otherwise the value is put by clients or links.
 *
 * PV and hardware input links are refused at init with an error, not ignored.
 */
#include "DevBiSoft.h"
#include "ConstantLink.h"
#include "PVRecord.h"
#include <cstdio>
#include "../PVA/PVALog.h"

long DevBiSoft::initRecord(PVRecord& record, void* privateData)
{
    const long status = DevSoftScalar::initRecord(record, privateData);
    if(status != 0) return status;

    PVValue::Node* value = record.value.find("value.index");
    if(value == 0 || value->kind != PVValue::Kind::Int32 ||
       value->int32Value < 0 || value->int32Value > 1)
        return -1;

    if(record.deviceInput.empty()) return 0;

    int32_t parsed = 0;
    if(!paras::parseConstantInt32(record.deviceInput, parsed) ||
       (parsed != 0 && parsed != 1))
    {
        PVA_LOG(LogLevel::ERROR,"DevBiSoft::initRecord(%s): INP '%s' must be CONSTANT 0 or 1; PV and hardware links are not implemented",
                    record.name.c_str(), record.deviceInput.c_str());
        return -1;
    }
    return record.value.setInt32("value.index", parsed) ? 0 : -1;
}
