// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ArchiveService.cpp
 * @brief PARAS archive service (pvAccess RPC).
 *
 * See ArchiveService.h.
 */
#include "ArchiveService.h"
#include "OSALMutex.h"
#include "PVValue.h"
#include "TypeDef.h"

#include <cmath>
#include <cstring>
#include <limits>

namespace paras {
namespace archiver {

namespace {

const uint8_t kInt32 = 0x22;
const uint8_t kInt64 = 0x23;

/** @brief The bytes of `v`, little-endian. */
template<class T> std::vector<uint8_t> littleEndian(const std::vector<T>& v)
{
    std::vector<uint8_t> out(v.size() * sizeof(T));
    for(std::size_t i = 0; i < v.size(); ++i)
    {
        uint64_t bits = 0;
        std::memcpy(&bits, &v[i], sizeof(T));
        for(std::size_t b = 0; b < sizeof(T); ++b)
            out[i * sizeof(T) + b] = static_cast<uint8_t>((bits >> (8 * b)) & 0xff);
    }
    return out;
}

/**
 * @brief Results are returned as an NTTable (columns of equal length), the
 *        pvAccess normative type for tabular data that MASAR clients expect.
 */
struct Table
{
    TypeDef type;
    TypeDef::Field* value;
    std::vector<std::string> labels;
    /** @brief An empty NTTable. */
    Table() : type(Struct, "epics:nt/NTTable:1.0"), value(0), labels()
    {
        type.addField(type.root(), StringArray, "labels");
        value = type.addStruct(type.root(), "value");
    }
    /** @brief Add a column. */
    void column(PVATypeCode code, const std::string& name)
    {
        type.addField(value, code, name);
        labels.push_back(name);
    }
    /** @brief Finish the table type and set its labels into `out`. */
    void finish(TypeDef& outType, PVValue& out)
    {
        type.assignOffsets();
        out.setStringArray("labels", labels);
        outType = std::move(type);
    }
};

/** @brief Samples as an NTTable. */
void sampleTable(const QueryResult& r, TypeDef& outType, PVValue& out)
{
    Table t;
    t.column(StringArray, "pv");
    t.column(StringArray, "time");
    t.column(Int64Array, "secondsPastEpoch");
    t.column(Int32Array, "nanoseconds");
    t.column(StringArray, "event");
    t.column(StringArray, "kind");
    t.column(Int32Array, "count");
    t.column(DoubleArray, "number");
    t.column(StringArray, "value");
    t.column(Int32Array, "severity");
    t.column(Int32Array, "status");
    t.column(StringArray, "message");
    t.column(StringArray, "protocol");
    std::vector<std::string> pv, time, event, kind, value, message, protocol;
    std::vector<int64_t> seconds;
    std::vector<int32_t> nanos, count, severity, status;
    std::vector<double> number;
    for(std::size_t i = 0; i < r.samples.size(); ++i)
    {
        const db::Sample& s = r.samples[i];
        int64_t sec = s.time / 1000000000, ns = s.time % 1000000000;
        if(ns < 0)
        {
            ns += 1000000000;
            --sec;
        }
        pv.push_back(s.pv);
        time.push_back(db::formatTime(s.time));
        seconds.push_back(sec);
        nanos.push_back(static_cast<int32_t>(ns));
        event.push_back(s.event);
        kind.push_back(kindName(s));
        count.push_back(static_cast<int32_t>(s.count()));
        number.push_back(s.kind == db::Sample::NUMBER && !s.array && s.numbers.size() == 1
                             ? s.numbers[0]
                             : (s.kind == db::Sample::ENUM ? s.enumIndex : std::numeric_limits<double>::quiet_NaN()));
        value.push_back(s.valueJson());
        severity.push_back(s.hasAlarm ? s.severity : 0);
        status.push_back(s.hasAlarm ? s.status : 0);
        message.push_back(s.message);
        protocol.push_back(s.protocol);
    }
    for(std::size_t i = 0; i < r.missing.size(); ++i)
    {
        pv.push_back(r.missing[i]);
        time.push_back(std::string());
        seconds.push_back(0);
        nanos.push_back(0);
        event.push_back("missing");
        kind.push_back("none");
        count.push_back(0);
        number.push_back(std::numeric_limits<double>::quiet_NaN());
        value.push_back("null");
        severity.push_back(3);                // INVALID: no archived value
        status.push_back(0);
        message.push_back("no archived value at or before this time");
        protocol.push_back(std::string());
    }
    t.finish(outType, out);
    out.setStringArray("value.pv", pv);
    out.setStringArray("value.time", time);
    out.setRawArray("value.secondsPastEpoch", kInt64, littleEndian(seconds));
    out.setRawArray("value.nanoseconds", kInt32, littleEndian(nanos));
    out.setStringArray("value.event", event);
    out.setStringArray("value.kind", kind);
    out.setRawArray("value.count", kInt32, littleEndian(count));
    out.setDoubleArray("value.number", number);
    out.setStringArray("value.value", value);
    out.setRawArray("value.severity", kInt32, littleEndian(severity));
    out.setRawArray("value.status", kInt32, littleEndian(status));
    out.setStringArray("value.message", message);
    out.setStringArray("value.protocol", protocol);
}

/** @brief Snapshot descriptions as an NTTable. */
void snapshotTable(const QueryResult& r, TypeDef& outType, PVValue& out)
{
    Table t;
    const char* names[] = {"id", "name", "comment", "author", "created", "at"};
    for(std::size_t i = 0; i < 6; ++i)
        t.column(StringArray, names[i]);
    t.column(Int32Array, "count");
    std::vector<std::string> cols[6];
    std::vector<int32_t> count;
    for(std::size_t i = 0; i < r.snapshots.size(); ++i)
    {
        const db::SnapshotInfo& s = r.snapshots[i];
        cols[0].push_back(s.id);
        cols[1].push_back(s.name);
        cols[2].push_back(s.comment);
        cols[3].push_back(s.author);
        cols[4].push_back(db::formatTime(s.created));
        cols[5].push_back(db::formatTime(s.at));
        count.push_back(static_cast<int32_t>(s.count));
    }
    t.finish(outType, out);
    for(std::size_t i = 0; i < 6; ++i)
        out.setStringArray(std::string("value.") + names[i], cols[i]);
    out.setRawArray("value.count", kInt32, littleEndian(count));
}

/** @brief Groups and their PVs as an NTTable. */
void groupTable(const QueryResult& r, TypeDef& outType, PVValue& out)
{
    Table t;
    t.column(StringArray, "group");
    t.column(StringArray, "system");
    t.column(StringArray, "description");
    t.column(Int32Array, "count");
    t.column(StringArray, "pvs");
    std::vector<std::string> group, pvs, system, description;
    std::vector<int32_t> count;
    for(std::map<std::string, std::vector<std::string> >::const_iterator g = r.groups.begin(); g != r.groups.end(); ++g)
    {
        group.push_back(g->first);
        std::map<std::string, std::pair<std::string, std::string> >::const_iterator info = r.groupInfo.find(g->first);
        system.push_back(info != r.groupInfo.end() ? info->second.first : std::string());
        description.push_back(info != r.groupInfo.end() ? info->second.second : std::string());
        count.push_back(static_cast<int32_t>(g->second.size()));
        std::string joined;
        for(std::size_t i = 0; i < g->second.size(); ++i)
            joined += (i ? "," : "") + g->second[i];
        pvs.push_back(joined);
    }
    t.finish(outType, out);
    out.setStringArray("value.group", group);
    out.setStringArray("value.system", system);
    out.setStringArray("value.description", description);
    out.setRawArray("value.count", kInt32, littleEndian(count));
    out.setStringArray("value.pvs", pvs);
}

} // namespace

const std::vector<std::string>& serviceArgumentNames()
{
    static const std::vector<std::string> names = {"function", "format", "pv", "pvs", "group", "system", "pattern", "start",
                                                   "end", "limit", "values", "at", "name", "comment", "author",
                                                   "id", "eventid"};
    return names;
}

/** @brief A service on `store`. */
ArchiveService::ArchiveService(const Config& config, std::unique_ptr<db::IArchiveStore> store)
    : config_(config), store_(std::move(store)), mutex_(pva::osal::createMutex())
{
}

/** @brief Frees the mutex. */
ArchiveService::~ArchiveService()
{
    delete mutex_;
}

void ArchiveService::toPV(const QueryResult& r, TypeDef& type, PVValue& value)
{
    value = PVValue();
    switch(r.kind)
    {
    case QueryResult::SAMPLES: sampleTable(r, type, value); break;
    case QueryResult::SNAPSHOTS: snapshotTable(r, type, value); break;
    case QueryResult::GROUPS: groupTable(r, type, value); break;
    case QueryResult::NAMES:
    {
        Table t;
        t.column(StringArray, "pv");
        t.finish(type, value);
        value.setStringArray("value.pv", r.names);
        break;
    }
    default:
        rpcResultString(r.text, type, value);
        break;
    }
}

/**
 * @brief A pvAccess RPC call (pvcall PARAS:ARCHIVE function=history pv=X ...):
 *        the arguments are a structure of strings; the reply is an NTTable or,
 *        with format=json, one string.
 *
 * The store is used by one call at a time (DBLayer stores are not shared
 * between threads), hence the mutex.
 */
bool ArchiveService::call(const PVValue& arguments, TypeDef& resultType, PVValue& result, std::string& error)
{
    QueryArgs args;
    const std::vector<std::string>& names = serviceArgumentNames();
    for(std::size_t i = 0; i < names.size(); ++i)
    {
        std::string v;
        if(rpcArgument(arguments, names[i], v))
            args[names[i]] = v;
    }
    const std::string function = args.count("function") ? args["function"] : std::string();
    if(function.empty())
    {
        error = "missing function= (listPVs, listGroups, history, valuesAt, saveSnapshot, listSnapshots, "
                "retrieveSnapshot, info)";
        return false;
    }
    QueryResult r;
    {
        pva::osal::LockGuard lock(*mutex_);
        if(!runQuery(*store_, config_, function, args, r, error))
            return false;
    }
    if(args.count("format") && args["format"] == "json")
        rpcResultString(resultJson(r), resultType, result);
    else
        toPV(r, resultType, result);
    return true;
}

} // namespace archiver
} // namespace paras
