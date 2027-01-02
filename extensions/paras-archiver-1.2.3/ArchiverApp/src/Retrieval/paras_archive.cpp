// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file paras_archive.cpp
 * @brief paras-archive: read the PARAS archive and restore values to PVs.
 *
 *   paras-archive --config archiver.json [--json] COMMAND ...     (reads the database)
 *   paras-archive --service PARAS:ARCHIVE [--json] COMMAND ...     (asks paras-archive-service)
 *
 *   pvs [PATTERN]                          archived PVs (glob * ?)
 *   groups                                 PV groups (masar.groups; else "all")
 *   history PV [--start T] [--end T] [--limit N] [--values]
 *   at [--at T] (PV... | --group G)        last value of each PV at T (default now)
 *   snapshot save [--at T] [--name N] [--comment C] [--author A] (PV... | --group G)
 *   snapshot list [--name N]
 *   snapshot show ID
 *   restore (--snapshot ID | [--at T] (PV... | --group G))
 *           [--dry-run] [--protocol ca|pva] [--only PV,PV] [--timeout S] [--yes]
 *   info
 *   call FUNCTION [name=value ...]         any retrieval function (ArchiveQuery.h)
 *   run save NAME --start T --end T (PV... | --group G) [--to DIR] [--comment C]
 *                                          copy a selected run (full rate) to its own
 *                                          location for ML (ArchiveRuns.h); run list; run show NAME
 *   migrate --to OTHER.json [--start T] [--end T] [PATTERN]
 *                                          copy the archive (any storage, e.g. hybrid
 *                                          HDF5 + MongoDB) into OTHER.json's storage
 *                                          (e.g. PostgreSQL), PV by PV, with snapshots
 *
 * The archive is the one the configuration's storage section names (any
 * DBLayer backend, or hybrid). Times: ISO 8601 (2026-12-06T08:15:30Z,
 * +05:30 offsets), seconds since 1970, now, now-10m, -3600.
 *
 * --json prints the result as JSON (ArchiveQuery.h, resultJson): what the
 * Python MASAR helper (tools/masar/paras_masar.py) reads when it has no
 * pvAccess module. restore writes only with --yes or --dry-run (a check),
 * so a mistyped command cannot change the machine.
 */
#include "ArchiveQuery.h"
#include "Restore.h"
#include "ArchiveRpcClient.h"
#include "ArchiveRuns.h"
#include "DBJson.h"

#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <set>
#include <string>
#include <vector>

using namespace paras;
using namespace paras::archiver;

namespace {

void usage(FILE* f)
{
    std::fprintf(f,
        "usage: paras-archive (--config FILE | --service NAME) [--json] COMMAND ...\n"
        "  pvs [PATTERN]                        archived PVs\n"
        "  groups                               configured PV groups\n"
        "  history PV [--start T] [--end T] [--limit N] [--values]\n"
        "  at [--at T] (PV... | --group G)      last value of each PV at T (default now)\n"
        "  snapshot save [--at T] [--name N] [--comment C] [--author A] (PV... | --group G)\n"
        "  snapshot list [--name N]\n"
        "  snapshot show ID\n"
        "  restore (--snapshot ID | [--at T] (PV... | --group G)) [--dry-run | --yes]\n"
        "          [--protocol ca|pva] [--only PV,PV] [--timeout S]\n"
        "  info\n"
        "  call FUNCTION [name=value ...]       e.g. call valuesAt group=RFQ at=now-1h\n"
        "  migrate --to OTHER.json [--start T] [--end T] [PATTERN]   copy into another storage\n"
        "  run save NAME --start T --end T (PV... | --group G) [--to DIR] [--comment C]\n"
        "  run list | run show NAME             selected runs for ML (NumPy: tools/masar/paras_runs.py)\n"
        "Times: 2026-12-06T08:15:30Z, 2026-12-06 14:00:00+05:30, 1765000000, now, now-10m, -3600\n");
}

/** @brief A value as JSON, cut to 60 characters. */
std::string shortValue(const db::Sample& s)
{
    std::string v = s.valueJson();
    if(v.size() > 60)
        v = v.substr(0, 56) + " ...";
    if(s.isWaveform())
        v = "[" + std::to_string(s.numbers.size()) + " points] " + v;
    return v;
}

/** @brief Print samples (and the snapshot header) as a table. */
void printSamples(const QueryResult& r)
{
    if(!r.snapshot.id.empty())
        std::printf("snapshot %s  name %s  at %s  (saved %s by %s)%s%s\n", r.snapshot.id.c_str(),
                    r.snapshot.name.c_str(), db::formatTime(r.snapshot.at).c_str(),
                    db::formatTime(r.snapshot.created).c_str(), r.snapshot.author.empty() ? "-" : r.snapshot.author.c_str(),
                    r.snapshot.comment.empty() ? "" : "\n  ", r.snapshot.comment.c_str());
    for(std::size_t i = 0; i < r.samples.size(); ++i)
    {
        const db::Sample& s = r.samples[i];
        const std::string alarm = s.hasAlarm && s.severity ? "  " + s.message + " (sev " + std::to_string(s.severity) + ")" : "";
        if(s.isValue())
            std::printf("%-32s %s  %s%s\n", s.pv.c_str(), db::formatTime(s.time).c_str(), shortValue(s).c_str(), alarm.c_str());
        else
            std::printf("%-32s %s  *** %s\n", s.pv.c_str(), db::formatTime(s.time).c_str(), s.event.c_str());
    }
    for(std::size_t i = 0; i < r.missing.size(); ++i)
        std::printf("%-32s *** no archived value\n", r.missing[i].c_str());
}

/** @brief Print a query result. */
void printResult(const QueryResult& r)
{
    switch(r.kind)
    {
    case QueryResult::SAMPLES:
        printSamples(r);
        break;
    case QueryResult::NAMES:
        for(std::size_t i = 0; i < r.names.size(); ++i)
            std::printf("%s\n", r.names[i].c_str());
        break;
    case QueryResult::GROUPS:
        for(std::map<std::string, std::vector<std::string> >::const_iterator g = r.groups.begin(); g != r.groups.end(); ++g)
        {
            std::printf("%s (%zu PVs):", g->first.c_str(), g->second.size());
            for(std::size_t i = 0; i < g->second.size(); ++i)
                std::printf(" %s", g->second[i].c_str());
            std::printf("\n");
        }
        break;
    case QueryResult::SNAPSHOTS:
        std::printf("%-26s %-12s %-31s %-31s %5s  %s\n", "ID", "NAME", "AT", "SAVED", "PVS", "AUTHOR / COMMENT");
        for(std::size_t i = 0; i < r.snapshots.size(); ++i)
        {
            const db::SnapshotInfo& s = r.snapshots[i];
            std::printf("%-26s %-12s %-31s %-31s %5zu  %s%s%s\n", s.id.c_str(), s.name.c_str(),
                        db::formatTime(s.at).c_str(), db::formatTime(s.created).c_str(), s.count,
                        s.author.c_str(), s.comment.empty() ? "" : " / ", s.comment.c_str());
        }
        break;
    case QueryResult::ID:
        std::printf("saved snapshot %s (%zu PVs at %s)\n", r.text.c_str(), r.snapshot.count,
                    db::formatTime(r.snapshot.at).c_str());
        for(std::size_t i = 0; i < r.missing.size(); ++i)
            std::printf("  not in the archive: %s\n", r.missing[i].c_str());
        break;
    case QueryResult::TEXT:
        std::printf("%s\n", r.text.c_str());
        break;
    }
}

} // namespace

/**
 * @brief The paras-archive command: parse function and arguments, open the
 *        archive directly (the configuration's storage) or call the RPC
 *        service, run the query and print it as text or JSON.
 */
int main(int argc, char** argv)
{
    std::string configPath, service;
    bool json = false;
    std::vector<std::string> words;
    QueryArgs args;
    RestoreOptions restoreOptions;
    bool yes = false;
    std::string only, snapshotId, migrateTo;
    for(int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        const bool hasValue = i + 1 < argc;
        if(a == "--config" && hasValue) configPath = argv[++i];
        else if(a == "--service" && hasValue) service = argv[++i];
        else if(a == "--json") json = true;
        else if(a == "--help" || a == "-h") { usage(stdout); return 0; }
        else if(a == "--start" && hasValue) args["start"] = argv[++i];
        else if(a == "--end" && hasValue) args["end"] = argv[++i];
        else if(a == "--limit" && hasValue) args["limit"] = argv[++i];
        else if(a == "--values") args["values"] = "true";
        else if(a == "--at" && hasValue) args["at"] = argv[++i];
        else if(a == "--group" && hasValue) args["group"] = argv[++i];
        else if(a == "--name" && hasValue) args["name"] = argv[++i];
        else if(a == "--comment" && hasValue) args["comment"] = argv[++i];
        else if(a == "--author" && hasValue) args["author"] = argv[++i];
        else if(a == "--snapshot" && hasValue) snapshotId = argv[++i];
        else if(a == "--dry-run") restoreOptions.dryRun = true;
        else if(a == "--yes") yes = true;
        else if(a == "--protocol" && hasValue) restoreOptions.protocol = argv[++i];
        else if(a == "--timeout" && hasValue) restoreOptions.timeoutSeconds = std::strtod(argv[++i], 0);
        else if(a == "--only" && hasValue) only = argv[++i];
        else if(a == "--to" && hasValue) migrateTo = argv[++i];
        else if(a.size() > 2 && a.compare(0, 2, "--") == 0)
        {
            std::fprintf(stderr, "paras-archive: unknown option %s\n", a.c_str());
            usage(stderr);
            return 2;
        }
        else words.push_back(a);
    }
    if((configPath.empty() == service.empty()) || words.empty())
    {
        usage(stderr);
        return 2;
    }
    Config config;
    std::string error;
    std::unique_ptr<db::IArchiveStore> store;
    if(!configPath.empty())
    {
        if(!loadConfig(configPath, config, error))
        {
            std::fprintf(stderr, "paras-archive: %s\n", error.c_str());
            return 1;
        }
        store = openArchive(config.storage, error);
        if(!store)
        {
            std::fprintf(stderr, "paras-archive: %s\n", error.c_str());
            return 1;
        }
    }
    if(words[0] == "migrate")
    {
        if(!store || migrateTo.empty())
        {
            std::fprintf(stderr, "paras-archive migrate: needs --config (source) and --to (target configuration)\n");
            return 2;
        }
        Config target;
        if(!loadConfig(migrateTo, target, error))
        {
            std::fprintf(stderr, "paras-archive: %s\n", error.c_str());
            return 1;
        }
        std::unique_ptr<db::IArchiveStore> to = db::createStore(storeConfig(target.storage, target.storage.type), error);
        if(!to)
        {
            std::fprintf(stderr, "paras-archive migrate: target: %s (the target must be one database, not hybrid)\n",
                         error.c_str());
            return 1;
        }
        db::HistoryQuery q;
        q.limit = 0;
        if((args.count("start") && !db::parseTime(args["start"], q.start, error)) ||
           (args.count("end") && !db::parseTime(args["end"], q.end, error)))
        {
            std::fprintf(stderr, "paras-archive migrate: %s\n", error.c_str());
            return 2;
        }
        const std::string pattern = words.size() > 1 ? words[1] : std::string("*");
        std::vector<std::string> pvs;
        if(!store->listPVs(pvs, error))
        {
            std::fprintf(stderr, "paras-archive migrate: %s\n", error.c_str());
            return 1;
        }
        std::size_t total = 0;
        for(std::size_t i = 0; i < pvs.size(); ++i)
        {
            if(!globMatch(pattern, pvs[i]))
                continue;
            q.pv = pvs[i];
            std::vector<db::Sample> samples;
            if(!store->history(q, samples, error))
            {
                std::fprintf(stderr, "paras-archive migrate: %s: %s\n", pvs[i].c_str(), error.c_str());
                return 1;
            }
            for(std::size_t k = 0; k < samples.size(); k += 1000)
            {
                const std::vector<db::Sample> batch(samples.begin() + k,
                                                    samples.begin() + std::min(samples.size(), k + 1000));
                if(!to->write(batch, error))
                {
                    std::fprintf(stderr, "paras-archive migrate: %s: %s\n", pvs[i].c_str(), error.c_str());
                    return 1;
                }
            }
            total += samples.size();
            if(!json)
                std::printf("%-32s %zu events\n", pvs[i].c_str(), samples.size());
        }
        std::vector<db::SnapshotInfo> snaps;
        std::size_t copied = 0;
        if(store->listSnapshots(std::string(), snaps, error))
            for(std::size_t i = 0; i < snaps.size(); ++i)
            {
                db::Snapshot snap;
                bool found = false;
                std::string id, err;
                if(store->loadSnapshot(snaps[i].id, snap, found, err) && found)
                {
                    snap.info.id = snaps[i].id;
                    if(to->saveSnapshot(snap, id, err))
                        ++copied;
                }
            }
        if(json)
            std::printf("{\"function\":\"migrate\",\"events\":%zu,\"snapshots\":%zu}\n", total, copied);
        else
            std::printf("migrated %zu events and %zu snapshots to %s\n", total, copied, to->describe().c_str());
        return 0;
    }

    if(words[0] == "run")
    {
        if(!store || words.size() < 2)
        {
            std::fprintf(stderr, "paras-archive run: needs --config and save|list|show\n");
            return 2;
        }
        const std::string dir = runsDirectory(config.storage);
        const std::string sub = words[1];
        if(sub == "list")
        {
            std::vector<RunInfo> runs;
            listRuns(dir, runs, error);
            if(json)
            {
                std::string out = "{\"function\":\"listRuns\",\"runs\":[";
                for(std::size_t i = 0; i < runs.size(); ++i)
                {
                    std::string m;
                    if(loadRunManifest(dir, runs[i].name, m, error))
                    {
                        while(!m.empty() && (m[m.size() - 1] == '\n'))
                            m.erase(m.size() - 1);
                        out += (i ? "," : "") + m;
                    }
                }
                std::printf("%s]}\n", out.c_str());
            }
            else
                for(std::size_t i = 0; i < runs.size(); ++i)
                    std::printf("%-24s %s .. %s  %zu PVs  %llu events  %.1f MB  %s  %s\n", runs[i].name.c_str(),
                                runs[i].start.c_str(), runs[i].end.c_str(), runs[i].pvs,
                                static_cast<unsigned long long>(runs[i].events), runs[i].bytes / 1e6,
                                runs[i].directory.c_str(), runs[i].comment.c_str());
            return 0;
        }
        if(sub == "show" && words.size() == 3)
        {
            std::string m;
            if(!loadRunManifest(dir, words[2], m, error))
            {
                std::fprintf(stderr, "paras-archive: %s\n", error.c_str());
                return 1;
            }
            std::printf("%s", m.c_str());
            return 0;
        }
        if(sub == "save" && words.size() >= 3)
        {
            RunRequest req;
            req.name = words[2];
            req.comment = args.count("comment") ? args["comment"] : std::string();
            req.author = args.count("author") ? args["author"] : (std::getenv("USER") ? std::getenv("USER") : "");
            req.directory = migrateTo;
            if(!args.count("start") || !args.count("end") || !db::parseTime(args["start"], req.start, error) ||
               !db::parseTime(args["end"], req.end, error))
            {
                std::fprintf(stderr, "paras-archive run save: --start and --end are required%s%s\n",
                             error.empty() ? "" : ": ", error.c_str());
                return 2;
            }
            QueryArgs a;
            std::string pvList;
            for(std::size_t i = 3; i < words.size(); ++i)
                pvList += (i > 3 ? "," : "") + words[i];
            if(!pvList.empty())
                a["pvs"] = pvList;
            if(args.count("group"))
                a["group"] = args["group"];
            std::string group;
            if(!resolvePVs(config, a, req.pvs, group, error))
            {
                std::fprintf(stderr, "paras-archive run save: %s\n", error.c_str());
                return 2;
            }
            RunInfo info;
            void (*print)(const std::string&, uint64_t) = [](const std::string& pv, uint64_t n) {
                std::printf("%-32s %llu events\n", pv.c_str(), static_cast<unsigned long long>(n));
                std::fflush(stdout);
            };
            if(!saveRun(*store, dir, req, info, error, json ? 0 : print))
            {
                std::fprintf(stderr, "paras-archive run save: %s\n", error.c_str());
                return 1;
            }
            if(json)
            {
                std::string m;
                loadRunManifest(dir, info.name, m, error);
                std::printf("%s", m.c_str());
            }
            else
                std::printf("run %s: %llu events, %.1f MB in %s\n", info.name.c_str(),
                            static_cast<unsigned long long>(info.events), info.bytes / 1e6, info.directory.c_str());
            return 0;
        }
        usage(stderr);
        return 2;
    }

    client::Context context;
    ArchiveRpcClient remote(context, service);

    const std::string command = words[0];
    std::vector<std::string> rest(words.begin() + 1, words.end());
    std::string function;
    std::string pvList;
    for(std::size_t i = 0; i < rest.size(); ++i)
        pvList += (i ? "," : "") + rest[i];

    if(command == "pvs")
    {
        function = "listPVs";
        if(!rest.empty())
            args["pattern"] = rest[0];
    }
    else if(command == "groups")
        function = "listGroups";
    else if(command == "info")
        function = "info";
    else if(command == "history")
    {
        if(rest.size() != 1)
        {
            std::fprintf(stderr, "paras-archive history: give one PV\n");
            return 2;
        }
        function = "history";
        args["pv"] = rest[0];
    }
    else if(command == "at")
    {
        function = "valuesAt";
        if(!pvList.empty())
            args["pvs"] = pvList;
    }
    else if(command == "snapshot" && !rest.empty())
    {
        const std::string sub = rest[0];
        pvList.clear();
        for(std::size_t i = 1; i < rest.size(); ++i)
            pvList += (i > 1 ? "," : "") + rest[i];
        if(sub == "save")
        {
            function = "saveSnapshot";
            if(!pvList.empty())
                args["pvs"] = pvList;
            if(!args.count("author"))
                if(const char* u = std::getenv("USER"))
                    args["author"] = u;
        }
        else if(sub == "list")
            function = "listSnapshots";
        else if(sub == "show" && rest.size() == 2)
        {
            function = "retrieveSnapshot";
            args["id"] = rest[1];
        }
        else
        {
            usage(stderr);
            return 2;
        }
    }
    else if(command == "call" && !rest.empty())
    {
        function = rest[0];
        for(std::size_t i = 1; i < rest.size(); ++i)
        {
            const std::size_t eq = rest[i].find('=');
            if(eq == std::string::npos || eq == 0)
            {
                std::fprintf(stderr, "paras-archive call: argument '%s': expected name=value\n", rest[i].c_str());
                return 2;
            }
            args[rest[i].substr(0, eq)] = rest[i].substr(eq + 1);
        }
    }
    else if(command == "restore")
    {
        if(!snapshotId.empty())
        {
            function = "retrieveSnapshot";
            args["id"] = snapshotId;
        }
        else
        {
            function = "valuesAt";
            if(!pvList.empty())
                args["pvs"] = pvList;
        }
        if(!restoreOptions.dryRun && !yes)
        {
            std::fprintf(stderr, "paras-archive restore: add --yes to write the PVs, or --dry-run to check only\n");
            return 2;
        }
    }
    else
    {
        usage(stderr);
        return 2;
    }

    QueryResult result;
    const bool ok = store ? runQuery(*store, config, function, args, result, error)
                          : remote.call(function, args, result, error);
    if(!ok)
    {
        std::fprintf(stderr, "paras-archive: %s\n", error.c_str());
        return 1;
    }
    if(command != "restore")
    {
        if(json)
            std::printf("%s\n", resultJson(result).c_str());
        else
            printResult(result);
        return 0;
    }

    /* restore */
    std::vector<db::Sample> samples;
    std::set<std::string> wanted;
    if(!only.empty())
    {
        std::vector<std::string> names;
        QueryArgs a;
        a["pvs"] = only;
        std::string g;
        resolvePVs(config, a, names, g, error);
        wanted.insert(names.begin(), names.end());
    }
    for(std::size_t i = 0; i < result.samples.size(); ++i)
        if(wanted.empty() || wanted.count(result.samples[i].pv))
            samples.push_back(result.samples[i]);
    const std::vector<RestoreResult> outcome = restore(context, samples, restoreOptions);
    context.close();
    int failed = 0;
    if(json)
    {
        std::string out = "{\"function\":\"restore\",\"dry_run\":";
        out += restoreOptions.dryRun ? "true" : "false";
        out += ",\"results\":[";
        for(std::size_t i = 0; i < outcome.size(); ++i)
        {
            out += i ? ",{\"pv\":" : "{\"pv\":";
            db::jsonQuote(out, outcome[i].pv);
            out += ",\"outcome\":\"";
            out += outcomeName(outcome[i].outcome);
            out += "\",\"value\":" + outcome[i].value + ",\"message\":";
            db::jsonQuote(out, outcome[i].message);
            out += '}';
        }
        out += "],\"missing\":[";
        for(std::size_t i = 0; i < result.missing.size(); ++i)
        {
            if(i)
                out += ',';
            db::jsonQuote(out, result.missing[i]);
        }
        out += "]}";
        std::printf("%s\n", out.c_str());
    }
    for(std::size_t i = 0; i < outcome.size(); ++i)
    {
        if(outcome[i].outcome == RestoreResult::FAILED)
            ++failed;
        if(!json)
            std::printf("%-32s %-8s %s%s%s\n", outcome[i].pv.c_str(), outcomeName(outcome[i].outcome),
                        outcome[i].value.size() > 50 ? (outcome[i].value.substr(0, 46) + " ...").c_str() : outcome[i].value.c_str(),
                        outcome[i].message.empty() ? "" : "  ", outcome[i].message.c_str());
    }
    if(!json)
        for(std::size_t i = 0; i < result.missing.size(); ++i)
            std::printf("%-32s %-8s no archived value\n", result.missing[i].c_str(), "skipped");
    return failed ? 1 : 0;
}
