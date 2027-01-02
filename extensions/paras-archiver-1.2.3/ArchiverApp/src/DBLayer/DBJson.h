/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DBJson.h
 * @brief DBLayer internal: JSON text helpers shared by the backends.
 */
#ifndef PARAS_DBJSON_H
#define PARAS_DBJSON_H

#include <string>

namespace paras {

struct JsonValue;

namespace db {

/** @brief Append `s` as a quoted JSON string. */
void jsonQuote(std::string& out, const std::string& s);
/** @brief Append a number; null for NaN and infinities (JSON has none). */
void jsonNumber(std::string& out, double v);
/**
 * @brief Shortest text that reads back as exactly `v`; "NaN", "Infinity",
 *        "-Infinity".
 */
std::string numberText(double v);
/** @brief A parsed value as compact JSON text. */
void jsonEncode(std::string& out, const JsonValue& v);
std::string jsonText(const JsonValue& v);

} // namespace db
} // namespace paras

#endif
