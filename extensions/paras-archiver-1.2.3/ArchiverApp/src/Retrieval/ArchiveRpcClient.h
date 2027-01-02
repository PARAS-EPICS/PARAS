/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ArchiveRpcClient.h
 * @brief PARAS archive service client: call paras-archive-service (pvAccess
 *        RPC, format=json) with the PARAS client and get the same QueryResult
 *        the service computed.
 *
 * For C++ tools and the Qt snapshot GUI (tools/masar/qt/ParasArchiveClient.h);
 * `paras-archive --service NAME` uses it, so an operator machine needs no
 * database access.
 *
 *     paras::client::Context ctx;
 *     ArchiveRpcClient archive(ctx, "PARAS:ARCHIVE");
 *     QueryResult snapshots;
 *     archive.call("listSnapshots", {}, snapshots, error);
 *     QueryResult snap;
 *     archive.call("retrieveSnapshot", {{"id", snapshots.snapshots[0].id}}, snap, error);
 *     restore(ctx, snap.samples, RestoreOptions());          // Restore.h
 */
#ifndef PARAS_ARCHIVE_RPC_CLIENT_H
#define PARAS_ARCHIVE_RPC_CLIENT_H

#include "ArchiveQuery.h"
#include "ParasClient.h"

namespace paras {
namespace archiver {

/**
 * @brief Calls the archive RPC service (PVA RPC): history, values at a time,
 *        snapshots.
 */
class ArchiveRpcClient
{
public:
    ArchiveRpcClient(client::Context& context, const std::string& service, double timeoutSeconds = 10.0);

    /**
     * @brief Blocking call; false with `error` (not connected, timeout, service
     *        error).
     */
    bool call(const std::string& function, const QueryArgs& args, QueryResult& result, std::string& error);
    /** @brief The same, with the raw JSON text of the result. */
    bool callJson(const std::string& function, const QueryArgs& args, std::string& json, std::string& error);

private:
    client::Context& context_;
    std::string service_;
    double timeout_;
    std::shared_ptr<client::Channel> channel_;
};

} // namespace archiver
} // namespace paras

#endif
