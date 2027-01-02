// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file document.hpp
 * @brief Test stub of bsoncxx documents (view, value, view_or_value) so the
 *        archiver tests build without the MongoDB C++ driver.
 */
#pragma once
#include <string>
namespace bsoncxx { namespace document {
/** @brief MongoDB driver stub: view. */
class view {};
/** @brief MongoDB driver stub: value. */
class value { public: bsoncxx::document::view view() const; };
/** @brief As in bsoncxx: a view, or a value owned by the call. */
class view_or_value
{
public:
    view_or_value(bsoncxx::document::view v);
    view_or_value(bsoncxx::document::value&& v);
};
} }
