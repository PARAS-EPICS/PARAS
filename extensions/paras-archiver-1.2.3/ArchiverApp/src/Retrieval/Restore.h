/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file Restore.h
 * @brief PARAS archive restore: write archived values (a snapshot, or the
 *        values at a time) back to their PVs with the PARAS client, over the
 *        protocol each was archived with (or one chosen for all).
 *
 * Used by `paras-archive restore` and by C++/Qt snapshot tools
 * (tools/masar/ParasArchiveClient).
 *
 * What is written: numbers and waveforms, strings and string arrays, enums
 * (by index). Not written, and reported: connection events, values stored
 * only as a structure (group PVs: restore their member PVs), and PVs that
 * do not connect within the timeout or are read-only. Every put waits for
 * completion (CA WRITE_NOTIFY / pvAccess put), so a reported success means
 * the IOC processed the value.
 */
#ifndef PARAS_ARCHIVE_RESTORE_H
#define PARAS_ARCHIVE_RESTORE_H

#include "DBLayer.h"
#include "ParasClient.h"

#include <string>
#include <vector>

namespace paras {
namespace archiver {

/** @brief How to restore: protocol, timeout, dry run. */
struct RestoreOptions
{
    std::string protocol;        ///< "" = each sample's own protocol; "ca" or "pva" for all
    double timeoutSeconds;       ///< connect + put, for all PVs together
    bool dryRun;                 ///< connect and check, write nothing
    /** @brief Each sample's protocol, 5 s, write. */
    RestoreOptions() : protocol(), timeoutSeconds(5.0), dryRun(false) {}
};

/** @brief What happened to one PV. */
struct RestoreResult
{
    std::string pv;
    std::string value;           ///< the value written (JSON)
    /** @brief Written, checked (dry run), skipped or failed. */
    enum Outcome { WRITTEN, CHECKED, SKIPPED, FAILED } outcome;
    std::string message;
    /** @brief A failure with no message. */
    RestoreResult() : pv(), value(), outcome(FAILED), message() {}
};

/**
 * @brief The client value for a sample; false (with the reason) if it cannot be
 *        written.
 */
bool restoreValue(const db::Sample& sample, client::Value& value, std::string& why);

/** @brief Write the samples (in parallel); one result per sample, in order. */
std::vector<RestoreResult> restore(client::Context& context, const std::vector<db::Sample>& samples,
                                   const RestoreOptions& options);

const char* outcomeName(RestoreResult::Outcome outcome);

} // namespace archiver
} // namespace paras

#endif
