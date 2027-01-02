// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ArchiveQuery.cpp
 * @brief PARAS archive retrieval operations.
 *
 * See ArchiveQuery.h.
 */
#include "ArchiveQuery.h"
#include "DBJson.h"
#include "Json.h"

#include <cstdlib>
#include <cstring>

namespace paras {
namespace archiver {

namespace {

/**
 * @brief The retrieval functions, with the names MASAR and the EPICS Archiver
 *        Appliance use as aliases, so existing clients can call them unchanged.
 */
const char* canonical(const std::string& f)
{
    if(f == "listPVs" || f == "pvs") return "listPVs";
    if(f == "listGroups" || f == "groups" || f == "retrieveServiceConfigs") return "listGroups";
    if(f == "history") return "history";
    if(f == "valuesAt" || f == "at") return "valuesAt";
    if(f == "saveSnapshot" || f == "save") return "saveSnapshot";
    if(f == "listSnapshots" || f == "snapshots" || f == "retrieveServiceEvents") return "listSnapshots";
    if(f == "retrieveSnapshot" || f == "snapshot") return "retrieveSnapshot";
    if(f == "info") return "info";
    return 0;
}

std::string arg(const QueryArgs& args, const char* name, const std::string& fallback = std::string())
{
    QueryArgs::const_iterator it = args.find(name);
    return it == args.end() || it->second.empty() ? fallback : it->second;
}

/**
 * @brief The time argument `name`, or `fallback` when absent.
 *
 * @return false with `error` when it is not a time
 */
bool timeArg(const QueryArgs& args, const char* name, db::TimeNs fallback, db::TimeNs& out, std::string& error)
{
    const std::string text = arg(args, name);
    if(text.empty())
    {
        out = fallback;
        return true;
    }
    if(!db::parseTime(text, out, error))
    {
        error = std::string(name) + ": " + error;
        return false;
    }
    return true;
}

/** @brief Split a comma- or space-separated list of names. */
void splitNames(const std::string& text, std::vector<std::string>& out)
{
    std::string current;
    for(std::size_t i = 0; i <= text.size(); ++i)
    {
        const char c = i < text.size() ? text[i] : ',';
        if(c == ',' || c == ' ' || c == '\t' || c == '\n')
        {
            if(!current.empty())
                out.push_back(current);
            current.clear();
        }
        else
            current += c;
    }
}

} // namespace

/** @brief The kind of a sample as text ("number", "string", ...). */
const char* kindName(const db::Sample& s)
{
    switch(s.kind)
    {
    case db::Sample::NUMBER: return "number";
    case db::Sample::STRING: return "string";
    case db::Sample::ENUM: return "enum";
    default: return "none";
    }
}

/**
 * @brief Shell-style patterns: * any run of characters, ? one character
 *        ("LLRF:*:FPWR").
 */
bool globMatch(const std::string& pattern, const std::string& text)
{
    std::size_t p = 0, t = 0, star = std::string::npos, mark = 0;
    while(t < text.size())
    {
        if(p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t]))
        {
            ++p;
            ++t;
        }
        else if(p < pattern.size() && pattern[p] == '*')
        {
            star = p++;
            mark = t;
        }
        else if(star != std::string::npos)
        {
            p = star + 1;
            t = ++mark;
        }
        else
            return false;
    }
    while(p < pattern.size() && pattern[p] == '*')
        ++p;
    return p == pattern.size();
}

/**
 * @brief Which PVs a call is about: named ones (pvs=A,B), a group from the
 *        configuration (group=RF), or all archived PVs.
 */
bool resolvePVs(const Config& config, const QueryArgs& args, std::vector<std::string>& pvs, std::string& group,
                std::string& error)
{
    pvs.clear();
    group = arg(args, "group");
    const std::string list = arg(args, "pvs", arg(args, "pv"));
    if(!group.empty() && !list.empty())
    {
        error = "give either pvs or group, not both";
        return false;
    }
    if(!group.empty())
    {
        std::map<std::string, std::vector<std::string> >::const_iterator g = config.groups.find(group);
        if(g == config.groups.end())
        {
            error = "no group \"" + group + "\" (listGroups shows the configured groups)";
            return false;
        }
        pvs = g->second;
        return true;
    }
    splitNames(list, pvs);
    if(pvs.empty())
    {
        error = "no PVs: give pvs=A,B,... or group=NAME";
        return false;
    }
    return true;
}

/**
 * @brief One retrieval call, used by all three front ends (the paras-archive
 *        command, the RPC service and its Qt/Python clients): dispatch on the
 *        function name, call the store, fill a QueryResult.
 *
 * The front ends only differ in how they show the result.
 */
bool runQuery(db::IArchiveStore& store, const Config& config, const std::string& functionIn, const QueryArgs& args,
              QueryResult& r, std::string& error)
{
    r = QueryResult();
    const char* function = canonical(functionIn);
    if(function == 0)
    {
        error = "unknown function \"" + functionIn +
                "\" (listPVs, listGroups, history, valuesAt, saveSnapshot, listSnapshots, retrieveSnapshot, info)";
        return false;
    }
    r.function = function;
    const std::string f = function;
    const db::TimeNs now = db::nowNs();

    if(f == "listPVs")
    {
        r.kind = QueryResult::NAMES;
        std::vector<std::string> all;
        if(!store.listPVs(all, error))
            return false;
        const std::string pattern = arg(args, "pattern", "*");
        for(std::size_t i = 0; i < all.size(); ++i)
            if(globMatch(pattern, all[i]))
                r.names.push_back(all[i]);
        return true;
    }
    if(f == "listGroups")
    {
        r.kind = QueryResult::GROUPS;
        const std::string system = arg(args, "system", "*");
        const std::string pattern = arg(args, "pattern", "*");
        for(std::map<std::string, std::vector<std::string> >::const_iterator g = config.groups.begin();
            g != config.groups.end(); ++g)
        {
            std::map<std::string, std::pair<std::string, std::string> >::const_iterator info = config.groupInfo.find(g->first);
            const std::pair<std::string, std::string> sd =
                info != config.groupInfo.end() ? info->second : std::make_pair(std::string(), std::string());
            if(!globMatch(system, sd.first) || !globMatch(pattern, g->first))
                continue;
            r.groups[g->first] = g->second;
            r.groupInfo[g->first] = sd;
        }
        return true;
    }
    if(f == "info")
    {
        r.kind = QueryResult::TEXT;
        r.text = "archive: " + store.describe() + "; archiver: " + config.name + "; service: " + config.masarService;
        return true;
    }
    if(f == "history")
    {
        r.kind = QueryResult::SAMPLES;
        db::HistoryQuery q;
        q.pv = arg(args, "pv");
        if(q.pv.empty())
        {
            error = "history needs pv=NAME";
            return false;
        }
        if(!timeArg(args, "start", db::kTimeMin, q.start, error) || !timeArg(args, "end", db::kTimeMax, q.end, error))
            return false;
        const std::string limit = arg(args, "limit", "1000");
        char* end = 0;
        const long long n = std::strtoll(limit.c_str(), &end, 10);
        if(*end != '\0' || n < 0 || n > 10000000)
        {
            error = "limit must be 0 (no limit) .. 10000000";
            return false;
        }
        q.limit = static_cast<std::size_t>(n);
        const std::string values = arg(args, "values", "false");
        q.valuesOnly = values == "true" || values == "1" || values == "yes";
        return store.history(q, r.samples, error);
    }
    if(f == "valuesAt" || f == "saveSnapshot")
    {
        std::vector<std::string> pvs;
        std::string group;
        db::TimeNs at;
        if(!resolvePVs(config, args, pvs, group, error) || !timeArg(args, "at", now, at, error))
            return false;
        db::Snapshot snap;
        if(!store.valuesAt(pvs, at, snap, error))
            return false;
        if(f == "valuesAt")
        {
            r.kind = QueryResult::SAMPLES;
            r.samples.swap(snap.values);
            r.missing.swap(snap.missing);
            return true;
        }
        snap.info.name = arg(args, "name", group.empty() ? std::string("custom") : group);
        snap.info.comment = arg(args, "comment");
        snap.info.author = arg(args, "author");
        snap.info.created = now;
        snap.info.at = at;
        snap.info.count = snap.values.size();
        std::string id;
        if(!store.saveSnapshot(snap, id, error))
            return false;
        r.kind = QueryResult::ID;
        r.text = id;
        r.snapshot = snap.info;
        r.snapshot.id = id;
        r.missing = snap.missing;
        return true;
    }
    if(f == "listSnapshots")
    {
        r.kind = QueryResult::SNAPSHOTS;
        std::vector<db::SnapshotInfo> all;
        db::TimeNs from, to;
        if(!timeArg(args, "start", db::kTimeMin, from, error) || !timeArg(args, "end", db::kTimeMax, to, error) ||
           !store.listSnapshots(arg(args, "name"), all, error))
            return false;
        const std::string comment = arg(args, "comment", "*"), author = arg(args, "author", "*");
        for(std::size_t i = 0; i < all.size(); ++i)
            if(globMatch(comment, all[i].comment) && globMatch(author, all[i].author) && all[i].created >= from &&
               all[i].created <= to)
                r.snapshots.push_back(all[i]);
        return true;
    }
    /* retrieveSnapshot */
    r.kind = QueryResult::SAMPLES;
    const std::string id = arg(args, "id", arg(args, "eventid"));
    if(id.empty())
    {
        error = "retrieveSnapshot needs id=SNAPSHOT-ID (listSnapshots shows them)";
        return false;
    }
    db::Snapshot snap;
    bool found = false;
    if(!store.loadSnapshot(id, snap, found, error))
        return false;
    if(!found)
    {
        error = "no snapshot \"" + id + "\"";
        return false;
    }
    r.snapshot = snap.info;
    r.snapshot.id = id;
    r.samples.swap(snap.values);
    r.missing.swap(snap.missing);
    return true;
}

/** @brief A sample as JSON. */
std::string sampleJson(const db::Sample& s)
{
    using db::jsonQuote;
    std::string out = "{\"pv\":";
    jsonQuote(out, s.pv);
    out += ",\"time\":";
    jsonQuote(out, db::formatTime(s.time));
    int64_t sec = s.time / 1000000000;
    int64_t ns = s.time % 1000000000;
    if(ns < 0)
    {
        ns += 1000000000;
        --sec;
    }
    out += ",\"secondsPastEpoch\":" + std::to_string(sec) + ",\"nanoseconds\":" + std::to_string(ns);
    out += ",\"event\":";
    jsonQuote(out, s.event);
    out += ",\"acquisition\":";
    jsonQuote(out, s.acquisition);
    out += ",\"protocol\":";
    jsonQuote(out, s.protocol);
    out += ",\"kind\":\"";
    out += kindName(s);
    out += s.array ? "\",\"array\":true" : "\",\"array\":false";
    out += ",\"count\":" + std::to_string(s.count());
    out += ",\"value\":";
    out += s.valueJson();
    if(s.hasAlarm)
    {
        out += ",\"severity\":" + std::to_string(s.severity) + ",\"status\":" + std::to_string(s.status) + ",\"message\":";
        jsonQuote(out, s.message);
    }
    if(!s.typeId.empty())
    {
        out += ",\"type\":";
        jsonQuote(out, s.typeId);
    }
    if(!s.structureJson.empty())
        out += ",\"structure\":" + s.structureJson;
    out += '}';
    return out;
}

/** @brief A snapshot description as JSON. */
std::string snapshotInfoJson(const db::SnapshotInfo& i)
{
    using db::jsonQuote;
    std::string out = "{\"id\":";
    jsonQuote(out, i.id);
    out += ",\"name\":";
    jsonQuote(out, i.name);
    out += ",\"comment\":";
    jsonQuote(out, i.comment);
    out += ",\"author\":";
    jsonQuote(out, i.author);
    out += ",\"created\":";
    jsonQuote(out, db::formatTime(i.created));
    out += ",\"at\":";
    jsonQuote(out, db::formatTime(i.at));
    out += ",\"count\":" + std::to_string(i.count) + "}";
    return out;
}

/** @brief A result as JSON (format=json), for scripts. */
std::string resultJson(const QueryResult& r)
{
    using db::jsonQuote;
    std::string out = "{\"function\":";
    jsonQuote(out, r.function);
    switch(r.kind)
    {
    case QueryResult::SAMPLES:
        if(!r.snapshot.id.empty())
            out += ",\"snapshot\":" + snapshotInfoJson(r.snapshot);
        out += ",\"samples\":[";
        for(std::size_t i = 0; i < r.samples.size(); ++i)
        {
            if(i)
                out += ',';
            out += sampleJson(r.samples[i]);
        }
        out += "],\"missing\":[";
        for(std::size_t i = 0; i < r.missing.size(); ++i)
        {
            if(i)
                out += ',';
            jsonQuote(out, r.missing[i]);
        }
        out += ']';
        break;
    case QueryResult::SNAPSHOTS:
        out += ",\"snapshots\":[";
        for(std::size_t i = 0; i < r.snapshots.size(); ++i)
        {
            if(i)
                out += ',';
            out += snapshotInfoJson(r.snapshots[i]);
        }
        out += ']';
        break;
    case QueryResult::NAMES:
        out += ",\"names\":[";
        for(std::size_t i = 0; i < r.names.size(); ++i)
        {
            if(i)
                out += ',';
            jsonQuote(out, r.names[i]);
        }
        out += ']';
        break;
    case QueryResult::GROUPS:
    {
        out += ",\"groups\":{";
        bool first = true;
        for(std::map<std::string, std::vector<std::string> >::const_iterator g = r.groups.begin(); g != r.groups.end(); ++g)
        {
            if(!first)
                out += ',';
            first = false;
            jsonQuote(out, g->first);
            out += ":[";
            for(std::size_t i = 0; i < g->second.size(); ++i)
            {
                if(i)
                    out += ',';
                jsonQuote(out, g->second[i]);
            }
            out += ']';
        }
        out += "},\"configs\":[";
        first = true;
        for(std::map<std::string, std::vector<std::string> >::const_iterator g = r.groups.begin(); g != r.groups.end(); ++g)
        {
            std::map<std::string, std::pair<std::string, std::string> >::const_iterator info = r.groupInfo.find(g->first);
            out += first ? "{\"name\":" : ",{\"name\":";
            first = false;
            jsonQuote(out, g->first);
            out += ",\"system\":";
            jsonQuote(out, info != r.groupInfo.end() ? info->second.first : std::string());
            out += ",\"description\":";
            jsonQuote(out, info != r.groupInfo.end() ? info->second.second : std::string());
            out += ",\"count\":" + std::to_string(g->second.size()) + "}";
        }
        out += ']';
        break;
    }
    case QueryResult::ID:
        out += ",\"id\":";
        jsonQuote(out, r.text);
        out += ",\"snapshot\":" + snapshotInfoJson(r.snapshot) + ",\"missing\":[";
        for(std::size_t i = 0; i < r.missing.size(); ++i)
        {
            if(i)
                out += ',';
            jsonQuote(out, r.missing[i]);
        }
        out += ']';
        break;
    case QueryResult::TEXT:
        out += ",\"text\":";
        jsonQuote(out, r.text);
        break;
    }
    out += '}';
    return out;
}

namespace {

std::string textOf(const JsonValue& o, const char* key)
{
    const JsonValue* v = o.get(key);
    return v != 0 && v->type == JsonValue::STRING ? v->text : std::string();
}

/** @brief The number `key` of `o`, or `fallback`. */
double numberOf(const JsonValue& o, const char* key, double fallback)
{
    const JsonValue* v = o.get(key);
    return v != 0 && v->type == JsonValue::NUMBER ? v->number : fallback;
}

/** @brief The time `key` of `o` (ns or ISO text), or 0. */
db::TimeNs timeOf(const JsonValue& o, const char* key)
{
    db::TimeNs t = 0;
    std::string err;
    const std::string text = textOf(o, key);
    if(!text.empty())
        db::parseTime(text, t, err);
    return t;
}

/**
 * @brief A sample from a JSON row.
 *
 * @return false with `error`
 */
bool rowToSample(const JsonValue& row, db::Sample& s, std::string& error)
{
    s = db::Sample();
    s.pv = textOf(row, "pv");
    s.time = timeOf(row, "time");             // ISO with ns: exact (secondsPastEpoch is a double here)
    s.event = textOf(row, "event");
    s.acquisition = textOf(row, "acquisition");
    s.protocol = textOf(row, "protocol");
    s.typeId = textOf(row, "type");
    s.iocTime = true;
    if(const JsonValue* v = row.get("value"))
    {
        if(v->type != JsonValue::NUL || textOf(row, "kind") == "number")
        {
            const std::string json = db::jsonText(*v);
            if(!s.setValueJson(json, error))
                return false;
        }
    }
    const JsonValue* array = row.get("array");
    if(s.kind != db::Sample::NONE && array != 0 && array->type == JsonValue::BOOL)
        s.array = array->boolean;
    if(row.get("severity") != 0)
    {
        s.hasAlarm = true;
        s.severity = static_cast<int>(numberOf(row, "severity", 0));
        s.status = static_cast<int>(numberOf(row, "status", 0));
        s.message = textOf(row, "message");
    }
    if(const JsonValue* st = row.get("structure"))
        s.structureJson = db::jsonText(*st);
    return true;
}

/** @brief A snapshot description from JSON. */
db::SnapshotInfo infoOf(const JsonValue& o)
{
    db::SnapshotInfo i;
    i.id = textOf(o, "id");
    i.name = textOf(o, "name");
    i.comment = textOf(o, "comment");
    i.author = textOf(o, "author");
    i.created = timeOf(o, "created");
    i.at = timeOf(o, "at");
    i.count = static_cast<std::size_t>(numberOf(o, "count", 0));
    return i;
}

/** @brief The strings of a JSON array. */
void stringList(const JsonValue* v, std::vector<std::string>& out)
{
    if(v != 0)
        for(std::size_t i = 0; i < v->items.size(); ++i)
            if(v->items[i].type == JsonValue::STRING)
                out.push_back(v->items[i].text);
}

} // namespace

/** @brief The reverse, for clients that received JSON from the RPC service. */
bool parseResultJson(const std::string& json, QueryResult& r, std::string& error)
{
    r = QueryResult();
    JsonValue root;
    if(!parseJson(json, root, error) || root.type != JsonValue::OBJECT)
    {
        error = "not a retrieval result: " + error;
        return false;
    }
    r.function = textOf(root, "function");
    if(const JsonValue* snap = root.get("snapshot"))
        r.snapshot = infoOf(*snap);
    stringList(root.get("missing"), r.missing);
    if(const JsonValue* samples = root.get("samples"))
    {
        r.kind = QueryResult::SAMPLES;
        for(std::size_t i = 0; i < samples->items.size(); ++i)
        {
            db::Sample s;
            if(!rowToSample(samples->items[i], s, error))
                return false;
            r.samples.push_back(s);
        }
    }
    else if(const JsonValue* snaps = root.get("snapshots"))
    {
        r.kind = QueryResult::SNAPSHOTS;
        for(std::size_t i = 0; i < snaps->items.size(); ++i)
            r.snapshots.push_back(infoOf(snaps->items[i]));
    }
    else if(const JsonValue* names = root.get("names"))
    {
        r.kind = QueryResult::NAMES;
        stringList(names, r.names);
    }
    else if(const JsonValue* groups = root.get("groups"))
    {
        r.kind = QueryResult::GROUPS;
        for(std::size_t i = 0; i < groups->members.size(); ++i)
            stringList(&groups->members[i].second, r.groups[groups->members[i].first]);
        if(const JsonValue* configs = root.get("configs"))
            for(std::size_t i = 0; i < configs->items.size(); ++i)
                r.groupInfo[textOf(configs->items[i], "name")] =
                    std::make_pair(textOf(configs->items[i], "system"), textOf(configs->items[i], "description"));
    }
    else if(root.get("id") != 0)
    {
        r.kind = QueryResult::ID;
        r.text = textOf(root, "id");
    }
    else
    {
        r.kind = QueryResult::TEXT;
        r.text = textOf(root, "text");
    }
    return true;
}

} // namespace archiver
} // namespace paras
