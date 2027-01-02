// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ConstantLink.cpp
 * @brief A constant link: an INP or DOL holding a number ("3.5") instead of a
 *        record name.
 *
 * It gives the record its value once, at initialisation, as in EPICS.
 */
#include "ConstantLink.h"

#include <cmath>
#include <limits>
#include <locale>
#include <sstream>

namespace paras {
namespace {

/** @brief `text` without leading and trailing blanks and tabs. */
std::string trim(const std::string& text)
{
    const std::string::size_type first = text.find_first_not_of(" \t");
    if(first == std::string::npos)
        return std::string();
    const std::string::size_type last = text.find_last_not_of(" \t");
    return text.substr(first, last - first + 1);
}

/**
 * @brief One whole number from a CONSTANT link: only digits, sign, '.' and
 *        exponent markers may appear (hex "0x1A" and names such as "inf" or
 *        "OTHER:PV" are refused up front), and nothing may follow the number.
 */
template<typename T>
bool parseWhole(const std::string& text, T& value)
{
    const std::string trimmed = trim(text);
    if(trimmed.empty())
        return false;

    /* Only decimal digits, sign, '.', and exponent markers may appear. This
     * rejects hex ("0x1A") and names ("inf", "OTHER:PV") up front. */
    if(trimmed.find_first_not_of("0123456789+-.eE") != std::string::npos)
        return false;

    std::istringstream stream(trimmed);
    stream.imbue(std::locale::classic());
    stream >> std::noskipws >> value;
    return !stream.fail() && stream.peek() == std::char_traits<char>::eof();
}

} // namespace

/**
 * @brief A CONSTANT link's value as a finite double.
 *
 * @return false when it is not one whole number
 */
bool parseConstantDouble(const std::string& text, double& value)
{
    double parsed = 0.0;
    if(!parseWhole(text, parsed) || !std::isfinite(parsed))
        return false;
    value = parsed;
    return true;
}

/**
 * @brief A CONSTANT link's value as a 32-bit integer (no fraction or exponent).
 *
 * @return false when it is not one or out of range
 */
bool parseConstantInt32(const std::string& text, int32_t& value)
{
    if(text.find_first_of(".eE") != std::string::npos)
        return false;  // integers only

    long long parsed = 0;
    if(!parseWhole(text, parsed))
        return false;
    if(parsed < std::numeric_limits<int32_t>::min() ||
       parsed > std::numeric_limits<int32_t>::max())
        return false;
    value = static_cast<int32_t>(parsed);
    return true;
}

} // namespace paras
