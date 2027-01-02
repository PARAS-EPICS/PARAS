/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ArchiveRuns.h
 * @brief PARAS archive runs: a selected time window of selected PVs, copied out
 *        of the archive (any DBLayer store, e.g. the 7-day chunk store) into a
 *        location of its own that is kept, for ML surrogate training and
 *        analysis.
 *
 *   \<runs_directory>/\<name>/run.json          manifest: name, comment, author, created,
 *                                             start, end, source, per PV: events, files
 *   \<runs_directory>/\<name>/pv/\<PV>/all.\<etype>x\<n>.dat|.idx   waveforms (chunk format)
 *   \<runs_directory>/\<name>/pv/\<PV>/all.jsonl                  every other event
 *
 * The data is in the chunk store's format with one partition ("all"), so a
 * run is read with numpy.memmap directly (tools/masar/paras_runs.py), and is
 * itself a "chunks" archive (one stage, partition "none") for paras-archive.
 * A run copied to another location (--to) is also recorded in the runs
 * directory (\<name>.json), so `run list` finds every run.
 */
#ifndef PARAS_ARCHIVE_RUNS_H
#define PARAS_ARCHIVE_RUNS_H

#include "Archiver.h"

#include <string>
#include <vector>

namespace paras {
namespace archiver {

/** @brief A run to export: name, comment, author, time range and PVs. */
struct RunRequest
{
    std::string name;            ///< letters, digits, . _ -
    std::string comment;
    std::string author;
    db::TimeNs start;
    db::TimeNs end;
    std::vector<std::string> pvs;
    std::string directory;       ///< where the data goes ("" = \<runs_directory>/\<name>)
    /** @brief An empty request. */
    RunRequest() : name(), comment(), author(), start(0), end(0), pvs(), directory() {}
};

/** @brief What a saved run holds: its description and size. */
struct RunInfo
{
    std::string name, comment, author, directory, created, start, end;
    std::size_t pvs;
    uint64_t events;
    uint64_t bytes;
    /** @brief An empty run. */
    RunInfo() : name(), comment(), author(), directory(), created(), start(), end(), pvs(0), events(0), bytes(0) {}
};

/**
 * @brief The runs directory of a configuration (storage.runs_directory, else
 *        \<last chunk stage>/runs for "chunks", else "runs").
 */
std::string runsDirectory(const StorageConfig& storage);

/**
 * @brief Copy the window out of `source` (paged, so any length fits in memory);
 *        `progress` (if set) is called per PV.
 */
bool saveRun(db::IArchiveStore& source, const std::string& runsDir, const RunRequest& request, RunInfo& info,
             std::string& error, void (*progress)(const std::string& pv, uint64_t events) = 0);
bool listRuns(const std::string& runsDir, std::vector<RunInfo>& runs, std::string& error);
/** @brief The manifest text of a run. */
bool loadRunManifest(const std::string& runsDir, const std::string& name, std::string& json, std::string& error);

} // namespace archiver
} // namespace paras

#endif
