// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file find.hpp
 * @brief Test stub of mongocxx::options::find (sort, limit) for the archiver
 *        tests.
 */
#pragma once
#include <cstdint>
#include <bsoncxx/document.hpp>
namespace mongocxx { namespace options {
/** @brief MongoDB driver stub: find. */
class find
{
public:
    find& sort(bsoncxx::document::view_or_value ordering);
    find& limit(std::int64_t limit);
    find& projection(bsoncxx::document::view_or_value projection);
};
} }
