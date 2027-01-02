/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_RECORD_FIELDS_H
#define PARAS_RECORD_FIELDS_H

/**
 * @file RecordFields.h
 * @brief Typed access to PVRecord::fields: the EPICS fields of a record that
 *        are not in its pvData structure (ESLO, ZRVL, RVAL, ...).
 *
 * Values are kept as text, as in a database file; numbers are parsed on read
 * and written with full precision. Call under the record lock.
 */

#include "PVRecord.h"

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace paras {

/**
 * @brief Typical use in record or device support (with the record locked):
 *     const double kx = paras::fieldNumber(record, "KX", 10.0);  // default 10
 *     paras::setFieldNumber(record, "SUM", sum);
 *     if(paras::fieldText(record, "LINR") == "SLOPE") ...
 */
inline std::string trimField(const std::string& text)
{
    const std::string::size_type b = text.find_first_not_of(" \t\r\n");
    if(b == std::string::npos)
        return std::string();
    const std::string::size_type e = text.find_last_not_of(" \t\r\n");
    return text.substr(b, e - b + 1);
}

/**
 * @brief True when the record's .db sets field `name` to something other than
 *        blanks.
 */
inline bool hasField(const PVRecord& record, const std::string& name)
{
    std::map<std::string, std::string>::const_iterator it = record.fields.find(name);
    return it != record.fields.end() && !trimField(it->second).empty();
}

inline std::string fieldText(const PVRecord& record, const std::string& name,
                             const std::string& fallback = std::string())
{
    std::map<std::string, std::string>::const_iterator it = record.fields.find(name);
    if(it == record.fields.end())
        return fallback;
    const std::string t = trimField(it->second);
    return t.empty() ? fallback : t;
}

/**
 * @brief Parse a whole field as a number (decimal, or 0x hexadecimal for
 *        integer fields such as MASK); `fallback` when absent, empty or not a
 *        number.
 */
inline double fieldNumber(const PVRecord& record, const std::string& name, double fallback = 0.0)
{
    const std::string t = fieldText(record, name);
    if(t.empty())
        return fallback;
    char* end = 0;
    errno = 0;
    double v;
    if(t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X'))
        v = static_cast<double>(std::strtoull(t.c_str(), &end, 16));
    else
        v = std::strtod(t.c_str(), &end);
    if(end == t.c_str() || *end != '\0')
        return fallback;
    return v;
}

/**
 * @brief The 32 bits of an integer held in a double, as EPICS keeps RVAL and
 *        the value of mbbiDirect/mbboDirect: -2147483648 (bit 31 of a signed
 *        value) and 2147483648 both give 0x80000000. A direct double ->
 *        uint32_t cast of a negative number is undefined: x86 wraps it, AArch64
 *        gives 0, which lost bit 31 on the boards.
 *
 * NaN and out-of-range give 0.
 */
inline uint32_t bitsOf(double v)
{
    if(!(v > -9.2e18 && v < 9.2e18))
        return 0;
    return static_cast<uint32_t>(static_cast<int64_t>(v));
}

/** @brief Set field `name` to `text` (as dbpf would). */
inline void setFieldText(PVRecord& record, const std::string& name, const std::string& text)
{
    record.fields[name] = text;
}

/**
 * @brief Set field `name` to a number, written as EPICS prints it: whole
 *        numbers without a decimal point, others with 17 significant digits
 *        (round-trips exactly).
 */
inline void setFieldNumber(PVRecord& record, const std::string& name, double value)
{
    char buf[40];
    if(std::isfinite(value) && value == std::floor(value) && std::fabs(value) < 9.0e15)
        std::snprintf(buf, sizeof buf, "%.0f", value);
    else
        std::snprintf(buf, sizeof buf, "%.17g", value);
    record.fields[name] = buf;
}

} // namespace paras

#endif
