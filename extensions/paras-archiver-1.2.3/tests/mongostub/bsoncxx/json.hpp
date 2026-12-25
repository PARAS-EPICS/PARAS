// SPDX-License-Identifier: LicenseRef-PARAS
#pragma once
#include <string>
#include "document.hpp"
namespace bsoncxx {
document::value from_json(const std::string& json);
enum class ExtendedJsonMode { k_legacy, k_relaxed, k_canonical };
std::string to_json(document::view view, ExtendedJsonMode mode = ExtendedJsonMode::k_legacy);
}
