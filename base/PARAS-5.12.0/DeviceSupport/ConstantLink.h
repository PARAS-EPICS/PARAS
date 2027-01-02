/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ConstantLink.h
 * @brief A constant link: an INP or DOL holding a number ("3.5") instead of a
 *        record name.
 */
#ifndef PARAS_CONSTANT_LINK_H
#define PARAS_CONSTANT_LINK_H

#include <stdint.h>
#include <string>

/**
 * @brief Parsing of CONSTANT input links (a numeric INP field).
 *
 * Accepted: optional surrounding spaces/tabs, an optional sign, and a decimal
 * number (with optional fraction and exponent for doubles). Parsing always
 * uses the classic "C" locale, so "10.5" is read the same regardless of any
 * setlocale() call made by an embedding application.
 *
 * Rejected: empty text, hexadecimal, inf/nan, trailing characters, values out
 * of range, and anything else, notably PV names such as "OTHER:PV", because
 * V17 implements CONSTANT links only.
 */
namespace paras {

bool parseConstantDouble(const std::string& text, double& value);
bool parseConstantInt32(const std::string& text, int32_t& value);

} // namespace paras

#endif
