// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file document.hpp
 * @brief Test stub of bsoncxx/builder/basic/document.hpp (make_document) so the
 *        archiver tests build without the MongoDB C++ driver.
 */
#pragma once
#include "../../document.hpp"
namespace bsoncxx { namespace builder { namespace basic {
/** @brief MongoDB driver stub: make_document. */
template<typename... Args> document::value make_document(Args&&...) { return document::value(); }
} } }
