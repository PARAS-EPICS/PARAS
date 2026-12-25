// SPDX-License-Identifier: LicenseRef-PARAS
#pragma once
#include <cstdint>
#include <bsoncxx/document.hpp>
namespace mongocxx { namespace options {
class find
{
public:
    find& sort(bsoncxx::document::view_or_value ordering);
    find& limit(std::int64_t limit);
    find& projection(bsoncxx::document::view_or_value projection);
};
} }
