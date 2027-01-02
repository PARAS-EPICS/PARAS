// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file uri.hpp
 * @brief Test stub of mongocxx::uri (a MongoDB connection string) for the
 *        archiver tests.
 */
#pragma once
#include <string>
/** @brief MongoDB driver stub: uri. */
namespace mongocxx { class uri { public: explicit uri(const std::string& text); }; }
