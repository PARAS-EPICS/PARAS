// SPDX-License-Identifier: LicenseRef-PARAS
#pragma once
#include "../../document.hpp"
namespace bsoncxx { namespace builder { namespace basic {
template<typename... Args> document::value make_document(Args&&...) { return document::value(); }
} } }
