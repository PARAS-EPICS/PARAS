// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file IOCCommands.cpp
 * @brief The IOC's shell commands (dbl, dbpr, dbgf, dbgrep, dbtr, dbior,
 *        pvlist, pvinfo, timeShow, postEvent ...): reports on records, fields
 *        and drivers, named as in EPICS iocsh.
 */
#include "IOCCommands.h"
#include "OSALTime.h"
#include <cstdio>

#include "../IOC/PARASIOC.h"
#include "../IOC/PARASRecordInstance.h"
#include "../PVA/TypeDef.h"
#include "../Registry/PARASRegistry.h"

#if defined(PARAS_OS_FREERTOS)
#include "OSALDiagFreeRTOS.h"
#endif

#include <sstream>
#include <iomanip>
#include <algorithm>

namespace paras {
namespace shell {
namespace {

/**
 * @brief "YYYY-MM-DD hh:mm:ss.nnnnnnnnn UTC" without libc time functions, which
 *        are not reliably available on embedded targets (civil-from-days).
 */
std::string formatUtc(const pva::osal::TimeStamp& t)
{
    const int64_t secs = t.secondsPastEpoch;
    int64_t days = secs / 86400;
    int64_t rem = secs % 86400;
    if(rem < 0) { rem += 86400; --days; }
    const int64_t z = days + 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t doe = z - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp = (5 * doy + 2) / 153;
    const int64_t d = doy - (153 * mp + 2) / 5 + 1;
    const int64_t m = mp < 10 ? mp + 3 : mp - 9;
    const int64_t y = yoe + era * 400 + (m <= 2 ? 1 : 0);
    /* Sized for the worst case of every int64 field, so nothing truncates. */
    char buf[160];
    std::snprintf(buf, sizeof(buf), "%04lld-%02lld-%02lld %02lld:%02lld:%02lld.%09d UTC",
                  (long long)y, (long long)m, (long long)d,
                  (long long)(rem / 3600), (long long)(rem / 60 % 60), (long long)(rem % 60),
                  (int)t.nanoseconds);
    return buf;
}

/**
 * @brief A non-negative decimal integer (at most 18 digits).
 *
 * @return false otherwise
 */
bool parseNonNegative(const std::string& text, int64_t& value)
{
    if(text.empty() || text.size() > 18) return false;
    int64_t v = 0;
    for(size_t i = 0; i < text.size(); ++i)
    {
        if(text[i] < '0' || text[i] > '9') return false;
        v = v * 10 + (text[i] - '0');
    }
    value = v;
    return true;
}

/** @brief A type code as the shell prints it (struct, int32, float64 ...). */
const char* typeName(PVATypeCode type)
{
    switch(type)
    {
    case Struct: return "struct";
    case StructureArray: return "struct[]";
    case Bool: return "bool";
    case Int32: return "int32";
    case Int64: return "int64";
    case Float64: return "float64";
    case String: return "string";
    case StringArray: return "string[]";
    case DoubleArray: return "float64[]";
    default: return "unknown";
    }
}

/**
 * @brief Append the layout of a structure, one field per line, indented by
 *        depth.
 */
void appendSchema(std::ostringstream& out, const TypeDef::Field* field,
                  const std::string& prefix, unsigned int depth)
{
    if(!field) return;
    for(std::vector<std::unique_ptr<TypeDef::Field> >::const_iterator it =
            field->children.begin(); it != field->children.end(); ++it)
    {
        const TypeDef::Field* child = it->get();
        const std::string path = prefix.empty() ? child->name : prefix + "." + child->name;
        out << std::string((depth + 1) * 2, ' ') << path << " : " << typeName(child->type) << "\n";
        if(!child->children.empty()) appendSchema(out, child, path, depth + 1);
    }
}



/**
 * @brief A value node as one line of text for dbpr/dbgf (arrays as their size).
 */
std::string nodeText(const PVValue::Node& node)
{
    std::ostringstream out;
    switch(node.kind)
    {
    case PVValue::Kind::None: out << "<undefined>"; break;
    case PVValue::Kind::Bool: out << (node.boolValue ? "true" : "false"); break;
    case PVValue::Kind::Int32: out << node.int32Value; break;
    case PVValue::Kind::Int64: out << node.int64Value; break;
    case PVValue::Kind::Float64: out << std::setprecision(12) << node.float64Value; break;
    case PVValue::Kind::String: out << '"' << node.stringValue << '"'; break;
    case PVValue::Kind::DoubleArray:
        out << "{" << node.doubleArrayValue.size() << "}[";
        for(size_t i=0;i<node.doubleArrayValue.size();++i) { if(i) out << ", "; out << node.doubleArrayValue[i]; }
        out << "]"; break;
    case PVValue::Kind::StringArray:
        out << "{" << node.stringArrayValue.size() << "}[";
        for(size_t i=0;i<node.stringArrayValue.size();++i) { if(i) out << ", "; out << '"' << node.stringArrayValue[i] << '"'; }
        out << "]"; break;
    case PVValue::Kind::Structure:
        out << "{";
        for(std::map<std::string, PVValue::Node>::const_iterator it=node.children.begin();it!=node.children.end();++it)
        { if(it!=node.children.begin()) out << ", "; out << it->first << "=" << nodeText(it->second); }
        out << "}"; break;
    case PVValue::Kind::StructureArray:
        out << "{" << node.structureArrayValue.size() << "}[";
        for(size_t i=0;i<node.structureArrayValue.size();++i) { if(i) out << ", "; out << nodeText(node.structureArrayValue[i]); }
        out << "]"; break;
    }
    return out.str();
}

/** @brief Append the leaf values of a value tree as path = value lines. */
void appendValues(std::ostringstream& out, const PVValue::Node& node, const std::string& prefix)
{
    if(node.kind == PVValue::Kind::Structure)
    {
        for(std::map<std::string, PVValue::Node>::const_iterator it=node.children.begin();it!=node.children.end();++it)
            appendValues(out, it->second, prefix.empty() ? it->first : prefix + "." + it->first);
    }
    else out << "  " << prefix << " = " << nodeText(node) << "\n";
}

/**
 * @brief SCAN period in the EPICS menu style: 100 ms -> ".1 second", 2500 ms ->
 *        "2.5 second", 1000 ms -> "1 second".
 */
std::string periodText(unsigned int ms)
{
    std::string text = std::to_string(ms / 1000);
    unsigned int frac = ms % 1000;
    if(frac != 0)
    {
        char digits[4];
        std::snprintf(digits, sizeof(digits), "%03u", frac);
        std::string f(digits);
        while(!f.empty() && f[f.size() - 1] == '0') f.erase(f.size() - 1);
        text = (ms < 1000 ? std::string() : text) + "." + f;
    }
    return text + " second";
}

/** @brief A record's SCAN as text (period, I/O Intr, Event or Passive). */
std::string scanText(const PARASRecordInstance& r)
{
    switch(r.scanMode)
    {
    case PARASRecordInstance::ScanPeriodic: return periodText(r.scanPeriodMs);
    case PARASRecordInstance::ScanIoIntr:   return "I/O Intr";
    case PARASRecordInstance::ScanEvent:    return "Event";
    case PARASRecordInstance::ScanPassive:
    default:                                return "Passive";
    }
}

/** @brief `text` padded with spaces to `width` (or followed by one space). */
std::string padRight(const std::string& text, size_t width)
{
    return text.size() >= width ? text + " " : text + std::string(width - text.size(), ' ');
}

/**
 * @brief One row per record for "dbl -l".
 *
 * Fields come from the record instance, which is read-only once the IOC is
 * running.
 */
struct DblRow
{
    std::string name, rtyp, scan, evnt, dtyp, pini, flnk;
};

/**
 * @brief Scan configuration totals for "dbl -l" and "dbl -s".
 *
 * Keys keep first-seen order so the output follows the database order.
 */
struct DblSummary
{
    size_t total, passive, ioIntr, unknown, pini;
    std::vector<std::pair<std::string, size_t> > periodic; ///< period -> count
    std::vector<std::pair<std::string, size_t> > event;    ///< EVNT -> count
    /** @brief All counts 0. */
    DblSummary() : total(0), passive(0), ioIntr(0), unknown(0), pini(0) {}

    /** @brief Count one more `key` in `v`. */
    static void bump(std::vector<std::pair<std::string, size_t> >& v, const std::string& key)
    {
        for(size_t i = 0; i < v.size(); ++i)
            if(v[i].first == key) { ++v[i].second; return; }
        v.push_back(std::make_pair(key, size_t(1)));
    }
    /** @brief The sum of the counts in `v`. */
    static size_t sum(const std::vector<std::pair<std::string, size_t> >& v)
    {
        size_t n = 0;
        for(size_t i = 0; i < v.size(); ++i) n += v[i].second;
        return n;
    }
    /** @brief The counts in `v` as "prefix key n, ...". */
    static std::string detail(const std::vector<std::pair<std::string, size_t> >& v,
                              const std::string& prefix)
    {
        std::string out;
        for(size_t i = 0; i < v.size(); ++i)
        {
            if(i) out += ", ";
            out += std::to_string(v[i].second) + " x " + prefix + v[i].first;
        }
        return out;
    }

    /** @brief Count record `r` in the summary (by SCAN, PINI, type). */
    void add(const PARASRecordInstance* r)
    {
        ++total;
        if(!r) { ++unknown; return; }
        if(r->processAtInit) ++pini;
        switch(r->scanMode)
        {
        case PARASRecordInstance::ScanPeriodic: bump(periodic, periodText(r->scanPeriodMs)); break;
        case PARASRecordInstance::ScanEvent:    bump(event, r->eventName); break;
        case PARASRecordInstance::ScanIoIntr:   ++ioIntr; break;
        default:                                ++passive; break;
        }
    }

    /** @brief "Total: 19 record(s): 15 Passive, 4 periodic (4 x .1 second)" */
    std::string line() const
    {
        std::string out = "Total: " + std::to_string(total) + " record(s): " +
                          std::to_string(passive) + " Passive";
        if(!periodic.empty())
            out += ", " + std::to_string(sum(periodic)) + " periodic (" + detail(periodic, "") + ")";
        if(!event.empty())
            out += ", " + std::to_string(sum(event)) + " Event (" + detail(event, "EVNT ") + ")";
        if(ioIntr) out += ", " + std::to_string(ioIntr) + " I/O Intr";
        if(unknown) out += ", " + std::to_string(unknown) + " without record instance";
        return out + "\n";
    }

    /** @brief Scan breakdown table for "dbl -s". */
    std::string table() const
    {
        std::ostringstream out;
        out << padRight("SCAN", 20) << "RECORDS\n";
        out << padRight("Passive", 20) << passive << "\n";
        for(size_t i = 0; i < periodic.size(); ++i)
            out << padRight(periodic[i].first, 20) << periodic[i].second << "\n";
        for(size_t i = 0; i < event.size(); ++i)
            out << padRight("Event (EVNT " + event[i].first + ")", 20) << event[i].second << "\n";
        if(ioIntr) out << padRight("I/O Intr", 20) << ioIntr << "\n";
        if(unknown) out << padRight("(no instance)", 20) << unknown << "\n";
        out << "Total: " << total << " record(s), " << pini << " with PINI YES\n";
        return out.str();
    }
};

} // anonymous namespace

/**
 * @brief The IOC's shell commands: pvlist, pvinfo, dbl, dbpr, dbgf, dbgrep,
 *        timeShow, timeSet, dbtr, postEvent, listRPC, dbior.
 *
 * Each collects what it needs under the record lock and prints only after the
 * lock is released.
 */
void registerIOCCommands(CommandRegistry& registry, PARASIOC& ioc)
{
    CommandInfo list;
    list.name = "pvlist";
    list.usage = "pvlist";
    list.description = "List registered process variables";
    list.handler = [&ioc](const std::vector<std::string>& args,
                          const CommandContext& context) -> int
    {
        if(args.size() != 1)
        {
            context.write("Usage: pvlist\n");
            return 1;
        }
        const std::vector<std::string> names = ioc.listRecordNames();
        for(std::vector<std::string>::const_iterator it = names.begin(); it != names.end(); ++it)
            context.write(*it + "\n");
        context.write("Total: " + std::to_string(names.size()) + " PV(s)\n");
        return 0;
    };
    std::string error;
    registry.add(list, &error);

    CommandInfo info;
    info.name = "pvinfo";
    info.usage = "pvinfo <pv-name>";
    info.description = "Show a PV's record and field schema";
    info.handler = [&ioc](const std::vector<std::string>& args,
                          const CommandContext& context) -> int
    {
        if(args.size() != 2)
        {
            context.write("Usage: pvinfo <pv-name>\n");
            return 1;
        }
        std::vector<std::string> details;
        const bool found = ioc.withRecord(args[1],
            [&details](const PVRecord& record)
            {
                std::ostringstream header;
                header << "PV: " << record.name << "\n";
                header << "Representation: ";
                if(record.dataType == PVDataType::NTScalar)
                    header << "NTScalar";
                else if(record.dataType == PVDataType::StructureArray)
                    header << "structure array";
                else
                    header << "structure";
                header << "\n";
                const TypeDef::Field* root = record.type.root();
                if(root && !root->id.empty())
                    header << "Structure ID: " << root->id << "\n";
                details.push_back(header.str());
                if(record.dataType == PVDataType::NTScalar)
                {
                    details.push_back("  value : float64\n");
                    details.push_back("  alarm.severity : int32\n");
                    details.push_back("  alarm.status : int32\n");
                    details.push_back("  alarm.message : string\n");
                    details.push_back("  timeStamp.secondsPastEpoch : int64\n");
                    details.push_back("  timeStamp.nanoseconds : int32\n");
                    details.push_back("  display/control/valueAlarm : metadata structures\n");
                }
                else
                {
                    details.push_back("Schema fields:\n");
                    std::ostringstream schema;
                    // Collect the schema while protected by the record lock;
                    // console output happens only after the callback returns.
                    appendSchema(schema, record.type.root(), "", 0);
                    details.push_back(schema.str());
                }
            });
        if(!found)
        {
            context.write("PV not found: " + args[1] + "\n");
            return 1;
        }
        for(std::vector<std::string>::const_iterator it = details.begin(); it != details.end(); ++it)
            context.write(*it);
        return 0;
    };
    registry.add(info, &error);

    CommandInfo listRecords;
    listRecords.name = "dbl";
    listRecords.usage = "dbl [-l] [-s]\n"
                        "  (none)  list record names\n"
                        "  -l      long listing: RTYP, SCAN, EVNT, DTYP, PINI, FLNK per record\n"
                        "  -s      scan summary: record count per SCAN setting and PINI\n"
                        "  -l -s   long listing followed by the scan summary";
    listRecords.description = "List database records (-l long listing, -s scan summary)";
    listRecords.handler = [&ioc](const std::vector<std::string>& args, const CommandContext& context) -> int
    {
        bool longList = false, summary = false;
        for(size_t i = 1; i < args.size(); ++i)
        {
            const std::string& a = args[i];
            bool ok = a.size() > 1 && a[0] == '-';
            for(size_t j = 1; ok && j < a.size(); ++j)
            {
                if(a[j] == 'l') longList = true;
                else if(a[j] == 's') summary = true;
                else ok = false;
            }
            if(!ok) { context.write("Usage: dbl [-l] [-s]\n"); return 1; }
        }

        const std::vector<std::string> names = ioc.listRecordNames();
        if(!longList && !summary)
        {
            for(std::vector<std::string>::const_iterator it=names.begin();it!=names.end();++it) context.write(*it+"\n");
            context.write("Total: "+std::to_string(names.size())+" record(s)\n");
            return 0;
        }

        DblSummary totals;
        std::vector<DblRow> rows;
        for(std::vector<std::string>::const_iterator it=names.begin();it!=names.end();++it)
        {
            const PARASRecordInstance* r = ioc.findRecord(*it);
            totals.add(r);
            if(!longList) continue;
            DblRow row;
            row.name = *it;
            row.rtyp = r ? r->type : "-";
            row.scan = r ? scanText(*r) : "-";
            row.evnt = (r && r->scanMode == PARASRecordInstance::ScanEvent && !r->eventName.empty()) ? r->eventName : "-";
            row.dtyp = (r && !r->deviceType.empty()) ? r->deviceType : "-";
            row.pini = r ? (r->processAtInit ? "YES" : "NO") : "-";
            row.flnk = (r && !r->forwardLinkName.empty()) ? r->forwardLinkName : "-";
            rows.push_back(row);
        }

        if(longList)
        {
            /* Column widths follow the longest entry, as in the header. */
            size_t w[6] = { 4, 4, 4, 4, 4, 4 };
            for(size_t i = 0; i < rows.size(); ++i)
            {
                w[0] = std::max(w[0], rows[i].name.size()); w[1] = std::max(w[1], rows[i].rtyp.size());
                w[2] = std::max(w[2], rows[i].scan.size()); w[3] = std::max(w[3], rows[i].evnt.size());
                w[4] = std::max(w[4], rows[i].dtyp.size()); w[5] = std::max(w[5], rows[i].pini.size());
            }
            std::ostringstream out;
            out << padRight("NAME", w[0] + 2) << padRight("RTYP", w[1] + 2) << padRight("SCAN", w[2] + 2)
                << padRight("EVNT", w[3] + 2) << padRight("DTYP", w[4] + 2) << padRight("PINI", w[5] + 2) << "FLNK\n";
            for(size_t i = 0; i < rows.size(); ++i)
                out << padRight(rows[i].name, w[0] + 2) << padRight(rows[i].rtyp, w[1] + 2)
                    << padRight(rows[i].scan, w[2] + 2) << padRight(rows[i].evnt, w[3] + 2)
                    << padRight(rows[i].dtyp, w[4] + 2) << padRight(rows[i].pini, w[5] + 2)
                    << rows[i].flnk << "\n";
            context.write(out.str());
            if(!summary) context.write(totals.line());
        }
        if(summary) context.write(totals.table());
        return 0;
    };
    registry.add(listRecords, &error);

    CommandInfo dbpr;
    dbpr.name = "dbpr";
    dbpr.usage = "dbpr [pv-name]";
    dbpr.description = "Print values for one record or all registered records";
    dbpr.handler = [&ioc](const std::vector<std::string>& args, const CommandContext& context) -> int
    {
        if(args.size()>2) { context.write("Usage: dbpr [pv-name]\n"); return 1; }
        std::vector<std::string> names = args.size()==2 ? std::vector<std::string>(1,args[1]) : ioc.listRecordNames();
        bool any=false;
        for(std::vector<std::string>::const_iterator it=names.begin();it!=names.end();++it)
        {
            PVSnapshot snapshot;
            if(!ioc.get(*it,snapshot)) { if(args.size()==2) { context.write("PV not found: "+*it+"\n"); return 1; } continue; }
            any=true; std::ostringstream out; out << snapshot.name << "\n"; appendValues(out,snapshot.value.root,""); context.write(out.str());
        }
        return any ? 0 : 1;
    };
    registry.add(dbpr, &error);

    CommandInfo dbgf;
    dbgf.name = "dbgf";
    dbgf.usage = "dbgf <pv-name.field>";
    dbgf.description = "Get one field from a record snapshot";
    dbgf.handler = [&ioc](const std::vector<std::string>& args, const CommandContext& context) -> int
    {
        if(args.size()!=2) { context.write("Usage: dbgf <pv-name.field>\n"); return 1; }
        const std::string::size_type dot=args[1].find('.');
        if(dot==std::string::npos) { context.write("Use dbgf <pv-name.field>\n"); return 1; }
        const std::string pv=args[1].substr(0,dot), field=args[1].substr(dot+1);
        PVSnapshot snapshot;
        if(!ioc.get(pv,snapshot)) { context.write("PV not found: "+pv+"\n"); return 1; }
        /* pvData path (value, alarm.severity, ...) or an EPICS field name. */
        static const char* const epics[][2] = {
            { "VAL", "value" }, { "SEVR", "alarm.severity" }, { "STAT", "alarm.message" },
            { "TIME", "timeStamp.secondsPastEpoch" }, { "EGU", "display.units" },
            { "PREC", "display.precision" }, { "HOPR", "display.limitHigh" }, { "LOPR", "display.limitLow" },
            { "DESC", "display.description" }, { "DRVH", "control.limitHigh" }, { "DRVL", "control.limitLow" },
            { "HIHI", "valueAlarm.highAlarmLimit" }, { "HIGH", "valueAlarm.highWarningLimit" },
            { "LOW", "valueAlarm.lowWarningLimit" }, { "LOLO", "valueAlarm.lowAlarmLimit" } };
        std::string path=field;
        const PVValue::Node* node=snapshot.value.find(path);
        for(std::size_t k=0; node==0 && k<sizeof(epics)/sizeof(epics[0]); ++k)
            if(field==epics[k][0]) { path=epics[k][1]; node=snapshot.value.find(path); }
        if(!node) { context.write("Field not found: "+field+" (EPICS names: VAL SEVR STAT EGU PREC HOPR LOPR DRVH DRVL HIHI HIGH LOW LOLO DESC TIME, or a pvData path)\n"); return 1; }
        if(field=="VAL" && node->kind==PVValue::Kind::Structure)
        {
            /* enum: index and its state string, as EPICS dbgf shows DBF_ENUM */
            const PVValue::Node* index=snapshot.value.find("value.index");
            const PVValue::Node* choices=snapshot.value.find("value.choices");
            std::string text=index ? nodeText(*index) : std::string();
            if(index && choices && choices->kind==PVValue::Kind::StringArray && index->int32Value>=0 &&
               static_cast<std::size_t>(index->int32Value)<choices->stringArrayValue.size())
                text+=" \""+choices->stringArrayValue[index->int32Value]+"\"";
            context.write(pv+"."+field+" = "+text+"\n"); return 0;
        }
        context.write(pv+"."+field+" = "+nodeText(*node)+"\n"); return 0;
    };
    registry.add(dbgf, &error);

    CommandInfo dbgrep;
    dbgrep.name = "dbgrep";
    dbgrep.usage = "dbgrep <substring>";
    dbgrep.description = "List record names containing a substring";
    dbgrep.handler = [&ioc](const std::vector<std::string>& args, const CommandContext& context) -> int
    {
        if(args.size()!=2) { context.write("Usage: dbgrep <substring>\n"); return 1; }
        const std::vector<std::string> names=ioc.listRecordNames(); size_t count=0;
        for(std::vector<std::string>::const_iterator it=names.begin();it!=names.end();++it)
            if(it->find(args[1])!=std::string::npos) { context.write(*it+"\n"); ++count; }
        context.write("Matches: "+std::to_string(count)+"\n"); return 0;
    };
    registry.add(dbgrep, &error);

    CommandInfo timeShow;
    timeShow.name = "timeShow";
    timeShow.usage = "timeShow";
    timeShow.description = "Show the IOC clock used for record timestamps (UTC)";
    timeShow.handler = [](const std::vector<std::string>& args, const CommandContext& context) -> int
    {
        if(args.size()!=1) { context.write("Usage: timeShow\n"); return 1; }
        pva::osal::TimeStamp now;
        if(!pva::osal::getCurrentTime(now))
        {
            context.write("No valid time: records keep their previous timestamp. "
                          "Set the clock with timeSet or register a time provider.\n");
            return 1;
        }
        context.write(formatUtc(now)+"  (secondsPastEpoch="+std::to_string(now.secondsPastEpoch)+
                      " nanoseconds="+std::to_string(now.nanoseconds)+")\n");
        return 0;
    };
    registry.add(timeShow, &error);

    CommandInfo timeSet;
    timeSet.name = "timeSet";
    timeSet.usage = "timeSet <secondsPastEpoch> [nanoseconds]";
    timeSet.description = "Set the IOC clock (FreeRTOS); seconds since 1970-01-01 UTC";
    timeSet.handler = [](const std::vector<std::string>& args, const CommandContext& context) -> int
    {
        if(args.size()<2 || args.size()>3) { context.write("Usage: timeSet <secondsPastEpoch> [nanoseconds]\n"); return 1; }
        int64_t seconds=0, ns=0;
        if(!parseNonNegative(args[1],seconds) || (args.size()==3 && (!parseNonNegative(args[2],ns) || ns>999999999)))
        { context.write("timeSet: seconds must be a non-negative integer, nanoseconds 0..999999999\n"); return 1; }
        if(!pva::osal::setCurrentTime(pva::osal::TimeStamp(seconds,static_cast<int32_t>(ns))))
        { context.write("timeSet: the clock is managed by the operating system on this target (use NTP/PTP)\n"); return 1; }
        context.write("Clock set to "+formatUtc(pva::osal::TimeStamp(seconds,static_cast<int32_t>(ns)))+"\n");
        return 0;
    };
    registry.add(timeSet, &error);

    CommandInfo dbtr;
    dbtr.name = "dbtr";
    dbtr.usage = "dbtr <record>";
    dbtr.description = "Process a record now (and its forward link), then print it";
    dbtr.handler = [&ioc](const std::vector<std::string>& args, const CommandContext& context) -> int
    {
        if(args.size()!=2) { context.write("Usage: dbtr <record>\n"); return 1; }
        if(ioc.findRecord(args[1])==0) { context.write("Record not found: "+args[1]+"\n"); return 1; }
        const bool ok=ioc.processRecord(args[1]);
        PVSnapshot snapshot;
        if(ioc.get(args[1],snapshot))
        {
            const PVValue::Node* value=snapshot.value.find("value");
            if(value) context.write(args[1]+".value = "+nodeText(*value)+"\n");
        }
        context.write(ok ? "Processed\n" : "Processing failed\n");
        return ok ? 0 : 1;
    };
    registry.add(dbtr, &error);

    CommandInfo postEvent;
    postEvent.name = "postEvent";
    postEvent.usage = "postEvent <event>";
    postEvent.description = "Post an event: process every record with SCAN Event and this EVNT";
    postEvent.handler = [&ioc](const std::vector<std::string>& args, const CommandContext& context) -> int
    {
        if(args.size()!=2) { context.write("Usage: postEvent <event>\n"); return 1; }
        if(!ioc.postEvent(args[1])) { context.write("No records listen to event: "+args[1]+"\n"); return 1; }
        context.write("Event posted: "+args[1]+"\n"); return 0;
    };
    registry.add(postEvent, &error);

    // RPC services are PVA channels (the target of pvcall). They are kept in
    // PARASRegistry ("rpc-service", PVA/PVARpc.cpp), and a running PVA server
    // records itself there ("protocol-server", "pva"); reading the registry
    // keeps the shell free of a link dependency on PVA (CA-only programs
    // share this code).
    CommandInfo listRpc;
    listRpc.name = "listRPC";
    listRpc.usage = "listRPC";
    listRpc.description = "List the RPC services this IOC serves over PVA (for pvcall)";
    listRpc.handler = [](const std::vector<std::string>& args, const CommandContext& context) -> int
    {
        if(args.size() != 1) { context.write("Usage: listRPC\n"); return 1; }
        PARASRegistry& registry = PARASRegistry::instance();
        if(registry.find("protocol-server", "pva") == 0)
        {
            context.write("This IOC does not serve PVA: no RPC services (they are PVA channels)\n");
            return 0;
        }
        const std::vector<std::string> names = registry.names("rpc-service");
        for(std::size_t i = 0; i < names.size(); ++i)
            context.write(names[i] + "\n");
        context.write("server    (built in: server information for EPICS pvlist <host>; not found by name search)\n");
        context.write("Total: " + std::to_string(names.size()) + " RPC service(s) and the built-in server channel\n");
        return 0;
    };
    registry.add(listRpc, &error);

    // dbior: driver reports, as EPICS dbior. A driver registers a function
    // returning its report text in PARASRegistry "driver-report" (Modbus
    // TCP: connections, state and counters), so the shell has no link
    // dependency on any driver.
    CommandInfo dbior;
    dbior.name = "dbior";
    dbior.usage = "dbior [driver]";
    dbior.description = "Driver reports (connections, state, counters), e.g. dbior \"Modbus TCP\"";
    dbior.handler = [](const std::vector<std::string>& args, const CommandContext& context) -> int
    {
        typedef std::string (*ReportFunction)();
        PARASRegistry& registry = PARASRegistry::instance();
        std::string wanted;
        for(std::size_t i = 1; i < args.size(); ++i)
            wanted += (i > 1 ? " " : "") + args[i];
        if(wanted.size() > 1 && wanted.front() == '"' && wanted.back() == '"')
            wanted = wanted.substr(1, wanted.size() - 2);
        const std::vector<std::string> names = registry.names("driver-report");
        int shown = 0;
        for(std::size_t i = 0; i < names.size(); ++i)
        {
            if(!wanted.empty() && names[i] != wanted)
                continue;
            ReportFunction* f = static_cast<ReportFunction*>(registry.find("driver-report", names[i]));
            context.write("Driver: " + names[i] + "\n" + (f != 0 && *f != 0 ? (*f)() : std::string()));
            ++shown;
        }
        if(shown == 0)
            context.write(wanted.empty() ? "No driver reports registered\n"
                                         : "No driver report named '" + wanted + "'\n");
        return 0;
    };
    registry.add(dbior, &error);

#if defined(PARAS_OS_FREERTOS)
    /* FreeRTOS target diagnostics (OSAL/FreeRTOS/OSALDiagFreeRTOS.cpp). */
    struct Diag { const char* name; const char* description; std::string (*report)(); };
    static const Diag diags[] = {
        { "netstat", "Network buffers (free, lowest, in use) and the socket list", &pva::osal::freertosNetworkReport },
        { "memstat", "Heap free and lowest", &pva::osal::freertosMemoryReport },
        { "tasks", "Tasks: state, priority, free stack", &pva::osal::freertosTaskReport },
    };
    for(const Diag& d : diags)
    {
        CommandInfo c;
        c.name = d.name;
        c.usage = d.name;
        c.description = d.description;
        std::string (*report)() = d.report;
        c.handler = [report](const std::vector<std::string>&, const CommandContext& context) -> int
        {
            context.write(report());
            return 0;
        };
        registry.add(c, &error);
    }
#endif
}

} // namespace shell
} // namespace paras
