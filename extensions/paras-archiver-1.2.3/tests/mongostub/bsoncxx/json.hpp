// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file json.hpp
 * @brief Test stub of bsoncxx/json.hpp (from_json, to_json) so the archiver
 *        tests build without the MongoDB C++ driver.
 */
#pragma once
#include <string>
#include "document.hpp"
namespace bsoncxx {
document::value from_json(const std::string& json);
/** @brief MongoDB driver stub: ExtendedJsonMode. */
enum class ExtendedJsonMode { k_legacy, k_relaxed, k_canonical };
std::string to_json(document::view view, ExtendedJsonMode mode = ExtendedJsonMode::k_legacy);
}
