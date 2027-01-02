// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file kvp.hpp
 * @brief Test stub of bsoncxx/builder/basic/kvp.hpp (kvp) so the archiver tests
 *        build without the MongoDB C++ driver.
 */
#pragma once
#include <string>
#include <utility>
namespace bsoncxx { namespace builder { namespace basic {
/** @brief MongoDB driver stub: kvp. */
template<typename K, typename V> std::pair<K, V> kvp(K&& k, V&& v) { return std::pair<K, V>(std::forward<K>(k), std::forward<V>(v)); }
} } }
