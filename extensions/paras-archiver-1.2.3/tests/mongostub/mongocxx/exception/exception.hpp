// SPDX-License-Identifier: LicenseRef-PARAS
#pragma once
#include <system_error>
namespace mongocxx { class exception : public std::system_error { public: using std::system_error::system_error; }; }
