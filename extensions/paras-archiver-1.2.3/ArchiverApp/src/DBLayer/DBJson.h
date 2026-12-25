/* SPDX-License-Identifier: LicenseRef-PARAS */
/*
 * DBLayer internal: JSON text helpers shared by the backends.
 */
#ifndef PARAS_DBJSON_H
#define PARAS_DBJSON_H

#include <string>

namespace paras {

struct JsonValue;

namespace db {

/* Append `s` as a quoted JSON string. */
void jsonQuote(std::string& out, const std::string& s);
/* Append a number; null for NaN and infinities (JSON has none). */
void jsonNumber(std::string& out, double v);
/* Shortest text that reads back as exactly `v`; "NaN", "Infinity", "-Infinity". */
std::string numberText(double v);
/* A parsed value as compact JSON text. */
void jsonEncode(std::string& out, const JsonValue& v);
std::string jsonText(const JsonValue& v);

} // namespace db
} // namespace paras

#endif
