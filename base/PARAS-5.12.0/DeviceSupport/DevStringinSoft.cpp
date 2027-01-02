// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevStringinSoft.cpp
 * @brief stringin Soft Channel: INP may be a string constant, quoted or not,
 *        the initial VAL; it is cut to 39 characters, the EPICS MAX_STRING_SIZE
 *        less the terminating NUL.
 */
#include "DevStringinSoft.h"
#include "PVRecord.h"

#include <string>

namespace {

const std::string::size_type kMaxStringLength = 39;   ///< MAX_STRING_SIZE - 1

/** @brief `text` without leading and trailing blanks and tabs. */
std::string trimmed(const std::string& text)
{
    const std::string::size_type b = text.find_first_not_of(" \t");
    if(b == std::string::npos)
        return std::string();
    const std::string::size_type e = text.find_last_not_of(" \t");
    return text.substr(b, e - b + 1);
}

} // namespace

long DevStringinSoft::initRecord(PVRecord& record, void* privateData)
{
    const long status = DevSoftScalar::initRecord(record, privateData);
    if(status != 0 || record.deviceInput.empty())
        return status;

    std::string value = trimmed(record.deviceInput);
    if(value.size() >= 2 && value[0] == '"' && value[value.size() - 1] == '"')
        value = value.substr(1, value.size() - 2);
    if(value.size() > kMaxStringLength)
        value.resize(kMaxStringLength);
    return record.value.setString("value", value) ? 0 : -1;
}
