// SPDX-License-Identifier: LicenseRef-PARAS
#pragma once
#include <string>
#include <utility>
namespace bsoncxx { namespace builder { namespace basic {
template<typename K, typename V> std::pair<K, V> kvp(K&& k, V&& v) { return std::pair<K, V>(std::forward<K>(k), std::forward<V>(v)); }
} } }
