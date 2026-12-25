// SPDX-License-Identifier: LicenseRef-PARAS
#pragma once
#include <string>
namespace bsoncxx { namespace document {
class view {};
class value { public: bsoncxx::document::view view() const; };
/* As in bsoncxx: a view, or a value owned by the call. */
class view_or_value
{
public:
    view_or_value(bsoncxx::document::view v);
    view_or_value(bsoncxx::document::value&& v);
};
} }
