/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ArchiveQuery.h
 * @brief PARAS archive retrieval: the operations of the MASAR-style API, shared
 *        by the paras-archive CLI and the paras-archive-service pvAccess RPC
 *        service, so both answer every question in the same way whatever the
 *        database.
 *
 *   function          arguments                              result
 *   ---------------   ------------------------------------   ------------------------------
 *   listPVs           [pattern]   (glob: * and ?)            names
 *   listGroups        [system] [pattern]                     groups (MASAR configurations) with
 *                                                            their system and description
 *   history           pv [start] [end] [limit] [values]      samples, oldest first
 *   valuesAt          pvs | group  [at]                      samples (+ missing PVs)
 *   saveSnapshot      pvs | group  [at] [name] [comment]     id (+ the snapshot's header)
 *                     [author]
 *   listSnapshots     [name] [comment] [author] (globs)      snapshots, newest first
 *                     [start] [end] (saved between)
 *   retrieveSnapshot  id                                     samples (+ missing PVs)
 *   info                                                     text
 *
 * Times: ISO 8601, seconds since 1970, or now / now-10m / -3600
 * (db::parseTime);
 * `at` defaults to now. `pvs`: names separated by commas or spaces.
 * Short aliases: pvs, groups, at, save, snapshots, snapshot.
 *
 * Applying values to PVs is done by the client (the GUI, or paras-archive
 * restore): the service only reads the archive and stores snapshots.
 */
#ifndef PARAS_ARCHIVE_QUERY_H
#define PARAS_ARCHIVE_QUERY_H

#include "Archiver.h"

#include <map>
#include <string>
#include <vector>

namespace paras {
namespace archiver {

typedef std::map<std::string, std::string> QueryArgs;

/**
 * @brief What a query returned: samples, snapshots, names, groups, an id or
 *        text.
 */
struct QueryResult
{
    /** @brief Which member holds the answer. */
    enum Kind { SAMPLES, SNAPSHOTS, NAMES, GROUPS, ID, TEXT };
    Kind kind;
    std::string function;                ///< canonical name of the function that ran
    std::vector<db::Sample> samples;
    std::vector<std::string> missing;    ///< valuesAt / retrieveSnapshot: PVs with no archived value
    db::SnapshotInfo snapshot;           ///< retrieveSnapshot, saveSnapshot: the header
    std::vector<db::SnapshotInfo> snapshots;
    std::vector<std::string> names;
    std::map<std::string, std::vector<std::string> > groups;
    std::map<std::string, std::pair<std::string, std::string> > groupInfo;   ///< system, description
    std::string text;                    ///< ID: the id; TEXT: the text
    /** @brief An empty text result. */
    QueryResult() : kind(TEXT), function(), samples(), missing(), snapshot(), snapshots(), names(), groups(), groupInfo(),
                    text() {}
};

/**
 * @brief Run one function; false with `error` for a bad request or a database
 *        error.
 */
bool runQuery(db::IArchiveStore& store, const Config& config, const std::string& function, const QueryArgs& args,
              QueryResult& result, std::string& error);

/**
 * @brief The result as JSON (what format=json returns and paras-archive --json prints):
 *   {"function": ..., "samples": [row...], "missing": [...], "snapshot": {...},
 *    "snapshots": [...], "names": [...], "groups": {...}, "id": ..., "text": ...}
 * (only the members the function fills). A row:
 *   {"pv", "time": ISO, "secondsPastEpoch", "nanoseconds", "event", "acquisition",
 *    "protocol", "kind": number|string|enum|none, "array", "count", "value",
 *    "severity", "status", "message", "type", "structure"}
 */
std::string resultJson(const QueryResult& result);
/**
 * @brief The inverse: a result read back from resultJson() text (RPC clients).
 */
bool parseResultJson(const std::string& json, QueryResult& result, std::string& error);
std::string sampleJson(const db::Sample& sample);
std::string snapshotInfoJson(const db::SnapshotInfo& info);

/** @brief "*"/"?" glob. */
bool globMatch(const std::string& pattern, const std::string& text);
/**
 * @brief PV names of `pvs` (comma or space separated) or of the configured
 *        `group`.
 */
bool resolvePVs(const Config& config, const QueryArgs& args, std::vector<std::string>& pvs, std::string& group,
                std::string& error);
const char* kindName(const db::Sample& s);

} // namespace archiver
} // namespace paras

#endif
