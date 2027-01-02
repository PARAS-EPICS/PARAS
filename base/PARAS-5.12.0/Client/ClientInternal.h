/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ClientInternal.h
 * @brief PARAS client core: internal interface between Context and the
 *        providers.
 */
#ifndef PARAS_CLIENT_INTERNAL_H
#define PARAS_CLIENT_INTERNAL_H

#include "ParasClient.h"

namespace paras {
namespace client {
namespace detail {

/** @brief The pvAccess provider (ClientPVA.cpp). */
std::shared_ptr<Context::PVAImpl> pvaStart(const Config& config);
std::shared_ptr<Channel> pvaChannel(const std::shared_ptr<Context::PVAImpl>& impl, const std::string& name);
void pvaStop(const std::shared_ptr<Context::PVAImpl>& impl);
std::string pvaTlsDescription(const std::shared_ptr<Context::PVAImpl>& impl);

} // namespace detail
} // namespace client
} // namespace paras

#endif
