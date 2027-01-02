// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevRawSoft.cpp
 * @brief "Raw Soft Channel": INP fills RVAL instead of VAL, so the record's own
 *        conversion (ai: ESLO/EOFF; bi/mbbi: MASK and state values) is applied,
 *        as if a raw reading had come from hardware.
 */
#include "DevRawSoft.h"

#include "ConstantLink.h"
#include "DeviceSupport.h"
#include "PVRecord.h"
#include "RecordFields.h"
#include "../PVA/PVALog.h"

#include <cstdlib>
#include <string>

/**
 * @brief Raw Soft Channel: INP must be a CONSTANT (decimal or 0x hex, as EPICS
 *        accepts for raw values), which becomes RVAL.
 */
long DevInputRawSoft::initRecord(PVRecord& record, void* privateData)
{
    const long status = DevSoftScalar::initRecord(record, privateData);
    if(status != 0 || record.deviceInput.empty())
        return status;
    /* Decimal, or hexadecimal (0x...), as EPICS accepts for raw values. */
    double raw = 0.0;
    const std::string text = paras::trimField(record.deviceInput);
    bool parsed = false;
    if(text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
    {
        char* end = 0;
        const unsigned long long v = std::strtoull(text.c_str() + 2, &end, 16);
        parsed = end != text.c_str() + 2 && *end == '\0';
        raw = static_cast<double>(v);
    }
    else
        parsed = paras::parseConstantDouble(record.deviceInput, raw);
    if(!parsed)
    {
        PVA_LOG(LogLevel::ERROR, "Raw Soft Channel %s: INP '%s' must be a CONSTANT",
                record.name.c_str(), record.deviceInput.c_str());
        return -1;
    }
    paras::setFieldNumber(record, "RVAL", static_cast<double>(static_cast<long long>(raw)));
    return 0;
}

long DevInputRawSoft::read(PVRecord&, void*)
{
    return kDeviceReadRaw;
}

long DevMbbiSoft::initRecord(PVRecord& record, void* privateData)
{
    const long status = DevSoftScalar::initRecord(record, privateData);
    if(status != 0 || record.deviceInput.empty())
        return status;
    int32_t index = 0;
    if(!paras::parseConstantInt32(record.deviceInput, index) || index < 0 || index > 15)
    {
        PVA_LOG(LogLevel::ERROR, "mbbi %s: INP '%s' must be a CONSTANT state index 0..15",
                record.name.c_str(), record.deviceInput.c_str());
        return -1;
    }
    return record.value.setInt32("value.index", index) ? 0 : -1;
}
