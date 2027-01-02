// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file exception.hpp
 * @brief Test stub of bsoncxx::exception so the archiver tests build without
 *        the MongoDB C++ driver.
 */
#pragma once
#include <system_error>
/** @brief MongoDB driver stub: exception. */
namespace bsoncxx { class exception : public std::system_error { public: using std::system_error::system_error; }; }
