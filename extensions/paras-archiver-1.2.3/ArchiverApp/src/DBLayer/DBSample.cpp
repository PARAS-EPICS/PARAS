// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DBSample.cpp
 * @brief DBLayer: Sample <-> archive document, snapshots as JSON, time helpers.
 *
 * The archive document is the one-line MongoDB extended JSON the archiver
 * has always written (Archiver.h). Keeping it as the common form means the
 * spool, the file store and MongoDB stay exactly as they were, and every
 * other backend maps the same fields to its own columns or stream fields.
 */
#include "DBLayer.h"
#include "DBJson.h"
#include "Json.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <limits>

namespace paras {
namespace db {

// ---- JSON writing helpers (DBJson.h) ---------------------------------------------

/** @brief JSON text helpers shared by every backend. */
void jsonQuote(std::string& out, const std::string& s)
{
    out += '"';
    for(std::size_t i = 0; i < s.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        switch(c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if(c < 0x20)
            {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            }
            else
                out += static_cast<char>(c);
        }
    }
    out += '"';
}

std::string numberText(double v)
{
    if(std::isnan(v))
        return "NaN";
    if(std::isinf(v))
        return v > 0 ? "Infinity" : "-Infinity";
    char buf[40];
    if(v == std::floor(v) && std::fabs(v) < 9.007e15)
    {
        std::snprintf(buf, sizeof buf, "%.0f", v);
        return buf;
    }
    /* The shortest of %.15g .. %.17g that reads back exactly. */
    for(int precision = 15; precision <= 17; ++precision)
    {
        std::snprintf(buf, sizeof buf, "%.*g", precision, v);
        if(std::strtod(buf, 0) == v)
            break;
    }
    return buf;
}

void jsonNumber(std::string& out, double v)
{
    if(!std::isfinite(v))
        out += "null";                 // JSON has no NaN; the archiver writes null too
    else
        out += numberText(v);
}

void jsonEncode(std::string& out, const JsonValue& v)
{
    switch(v.type)
    {
    case JsonValue::NUL: out += "null"; break;
    case JsonValue::BOOL: out += v.boolean ? "true" : "false"; break;
    case JsonValue::NUMBER: jsonNumber(out, v.number); break;
    case JsonValue::STRING: jsonQuote(out, v.text); break;
    case JsonValue::ARRAY:
        out += '[';
        for(std::size_t i = 0; i < v.items.size(); ++i)
        {
            if(i)
                out += ',';
            jsonEncode(out, v.items[i]);
        }
        out += ']';
        break;
    case JsonValue::OBJECT:
        out += '{';
        for(std::size_t i = 0; i < v.members.size(); ++i)
        {
            if(i)
                out += ',';
            jsonQuote(out, v.members[i].first);
            out += ':';
            jsonEncode(out, v.members[i].second);
        }
        out += '}';
        break;
    }
}

/** @brief A JSON value as text. */
std::string jsonText(const JsonValue& v)
{
    std::string out;
    jsonEncode(out, v);
    return out;
}

namespace {

/**
 * @brief Integer division rounding down (towards minus infinity).
 *
 * C++ rounds towards zero, which is wrong for times before 1970: -1 ns must be
 * in the second -1, not 0.
 */
int64_t floorDiv(int64_t a, int64_t b)
{
    int64_t q = a / b;
    if((a % b != 0) && ((a < 0) != (b < 0)))
        --q;
    return q;
}

/**
 * @brief MongoDB extended JSON for a date: {"$date": {"$numberLong": "\<ms>"}}.
 *
 * Using MongoDB's format for every backend means a file archive or a spool can
 * be imported into MongoDB as it is.
 */
void jsonDate(std::string& out, int64_t ms)
{
    out += "{\"$date\":{\"$numberLong\":\"";
    out += std::to_string(ms);
    out += "\"}}";
}

/** @brief "2026-12-06T08:15:30.25Z" etc. (see parseTime). */
bool parseIso(const std::string& text, TimeNs& out)
{
    int year, month, day, hour = 0, minute = 0;
    char sep = 0;
    int used = 0;
    if(std::sscanf(text.c_str(), "%4d-%2d-%2d%n", &year, &month, &day, &used) != 3 || used != 10)
        return false;
    std::size_t pos = 10;
    double second = 0;
    if(pos < text.size() && (text[pos] == 'T' || text[pos] == ' '))
    {
        sep = text[pos];
        (void)sep;
        ++pos;
        int n = 0;
        if(std::sscanf(text.c_str() + pos, "%2d:%2d%n", &hour, &minute, &n) != 2 || n != 5)
            return false;
        pos += 5;
        if(pos < text.size() && text[pos] == ':')
        {
            ++pos;
            const char* begin = text.c_str() + pos;
            char* end = 0;
            second = std::strtod(begin, &end);
            if(end == begin || second < 0 || second >= 61)
                return false;
            pos += static_cast<std::size_t>(end - begin);
        }
    }
    int offsetMinutes = 0;
    if(pos < text.size())
    {
        const std::string zone = text.substr(pos);
        if(zone == "Z" || zone == "z")
            offsetMinutes = 0;
        else if((zone[0] == '+' || zone[0] == '-') && zone.size() >= 3)
        {
            int oh = 0, om = 0;
            if(std::sscanf(zone.c_str() + 1, "%2d:%2d", &oh, &om) < 1 &&
               std::sscanf(zone.c_str() + 1, "%2d%2d", &oh, &om) < 1)
                return false;
            offsetMinutes = (oh * 60 + om) * (zone[0] == '-' ? -1 : 1);
        }
        else
            return false;
    }
    if(month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59)
        return false;
    std::tm tm;
    std::memset(&tm, 0, sizeof tm);
    tm.tm_year = year - 1900;
    tm.tm_mon = month - 1;
    tm.tm_mday = day;
    tm.tm_hour = hour;
    tm.tm_min = minute;
    const int64_t seconds = static_cast<int64_t>(::timegm(&tm)) - static_cast<int64_t>(offsetMinutes) * 60;
    const double whole = std::floor(second);
    out = (seconds + static_cast<int64_t>(whole)) * 1000000000LL +
          static_cast<int64_t>(std::llround((second - whole) * 1e9));
    return true;
}

/* Extended JSON number or date wrappers ({"$numberDouble": "1.5"}, ...). */
/**
 * @brief A number may come as plain JSON or in MongoDB's extended forms
 *        ({"$numberDouble": "NaN"}, {"$numberLong": "..."}), as mongocxx
 *        returns documents: accept all of them.
 */
bool extendedNumber(const JsonValue& v, double& out)
{
    if(v.type == JsonValue::NUMBER)
    {
        out = v.number;
        return true;
    }
    if(v.type == JsonValue::NUL)
    {
        out = std::numeric_limits<double>::quiet_NaN();
        return true;
    }
    if(v.type != JsonValue::OBJECT || v.members.size() != 1)
        return false;
    const std::string& key = v.members[0].first;
    const JsonValue& inner = v.members[0].second;
    if(key != "$numberDouble" && key != "$numberInt" && key != "$numberLong" && key != "$numberDecimal")
        return false;
    if(inner.type == JsonValue::NUMBER)
    {
        out = inner.number;
        return true;
    }
    if(inner.type != JsonValue::STRING)
        return false;
    if(inner.text == "NaN")
        out = std::numeric_limits<double>::quiet_NaN();
    else if(inner.text == "Infinity")
        out = std::numeric_limits<double>::infinity();
    else if(inner.text == "-Infinity")
        out = -std::numeric_limits<double>::infinity();
    else
        out = std::strtod(inner.text.c_str(), 0);
    return true;
}

/**
 * @brief {"$date": {"$numberLong": "ms"}} | {"$date": "ISO"} | {"$date": ms} ->
 *        ms
 */
bool extendedDate(const JsonValue& v, int64_t& ms)
{
    const JsonValue* d = v.type == JsonValue::OBJECT ? v.get("$date") : 0;
    if(d == 0)
    {
        double n;
        if(extendedNumber(v, n) && std::isfinite(n))
        {
            ms = static_cast<int64_t>(n);
            return true;
        }
        return false;
    }
    if(d->type == JsonValue::STRING)
    {
        TimeNs ns;
        if(!parseIso(d->text, ns))
            return false;
        ms = floorDiv(ns, 1000000);
        return true;
    }
    double n;
    if(!extendedNumber(*d, n) || !std::isfinite(n))
        return false;
    ms = static_cast<int64_t>(n);
    return true;
}

bool readValue(const JsonValue& v, Sample& s, std::string& error)
{
    double n;
    if(extendedNumber(v, n))
    {
        s.kind = Sample::NUMBER;
        s.array = false;
        s.numbers.assign(1, n);
        return true;
    }
    switch(v.type)
    {
    case JsonValue::STRING:
        s.kind = Sample::STRING;
        s.array = false;
        s.strings.assign(1, v.text);
        return true;
    case JsonValue::BOOL:
        s.kind = Sample::NUMBER;
        s.array = false;
        s.numbers.assign(1, v.boolean ? 1.0 : 0.0);
        return true;
    case JsonValue::ARRAY:
    {
        s.array = true;
        bool strings = false;
        for(std::size_t i = 0; i < v.items.size(); ++i)
            if(v.items[i].type == JsonValue::STRING)
                strings = true;
        if(strings)
        {
            s.kind = Sample::STRING;
            s.strings.clear();
            for(std::size_t i = 0; i < v.items.size(); ++i)
                s.strings.push_back(v.items[i].type == JsonValue::STRING ? v.items[i].text : jsonText(v.items[i]));
            return true;
        }
        s.kind = Sample::NUMBER;
        s.numbers.clear();
        s.numbers.reserve(v.items.size());
        for(std::size_t i = 0; i < v.items.size(); ++i)
        {
            if(!extendedNumber(v.items[i], n))
            {
                error = "value: array element " + std::to_string(i) + " is not a number or text";
                return false;
            }
            s.numbers.push_back(n);
        }
        return true;
    }
    case JsonValue::OBJECT:
    {
        const JsonValue* index = v.get("index");
        if(index != 0 && extendedNumber(*index, n))
        {
            s.kind = Sample::ENUM;
            s.array = false;
            s.enumIndex = static_cast<int>(n);
            const JsonValue* choice = v.get("choice");
            s.enumChoice = choice != 0 && choice->type == JsonValue::STRING ? choice->text : std::string();
            return true;
        }
        error = "value: an object must be an enum {index, choice}";
        return false;
    }
    default:
        break;
    }
    error = "value: unsupported JSON type";
    return false;
}

/** @brief The string of a JSON value, or "". */
std::string textOf(const JsonValue* v)
{
    return v != 0 && v->type == JsonValue::STRING ? v->text : std::string();
}

/** @brief The number of a JSON value as an int, or `fallback`. */
int intOf(const JsonValue* v, int fallback)
{
    double n;
    return v != 0 && extendedNumber(*v, n) && std::isfinite(n) ? static_cast<int>(n) : fallback;
}

} // namespace

// ---- Sample -------------------------------------------------------------------------

std::size_t Sample::count() const
{
    switch(kind)
    {
    case NUMBER: return numbers.size();
    case STRING: return strings.size();
    case ENUM: return 1;
    default: return 0;
    }
}

std::string Sample::valueJson() const
{
    std::string out;
    switch(kind)
    {
    case NUMBER:
        if(!array && numbers.size() == 1)
            jsonNumber(out, numbers[0]);
        else
        {
            out.reserve(numbers.size() * 12 + 2);
            out += '[';
            for(std::size_t i = 0; i < numbers.size(); ++i)
            {
                if(i)
                    out += ',';
                jsonNumber(out, numbers[i]);
            }
            out += ']';
        }
        break;
    case STRING:
        if(!array && strings.size() == 1)
            jsonQuote(out, strings[0]);
        else
        {
            out += '[';
            for(std::size_t i = 0; i < strings.size(); ++i)
            {
                if(i)
                    out += ',';
                jsonQuote(out, strings[i]);
            }
            out += ']';
        }
        break;
    case ENUM:
        out += "{\"index\":";
        out += std::to_string(enumIndex);
        out += ",\"choice\":";
        jsonQuote(out, enumChoice);
        out += '}';
        break;
    default:
        out += "null";
    }
    return out;
}

bool Sample::setValueJson(const std::string& json, std::string& error)
{
    JsonValue v;
    if(!parseJson(json, v, error))
        return false;
    numbers.clear();
    strings.clear();
    return readValue(v, *this, error);
}

// ---- Element types -----------------------------------------------------------------------

std::string elementTypeOf(const std::string& nativeIn)
{
    std::string t = nativeIn;
    if(t.size() > 2 && t.compare(t.size() - 2, 2, "[]") == 0)
        t.erase(t.size() - 2);
    static const char* const table[][2] = {
        {"double", "f64"}, {"float", "f32"}, {"int64", "i64"}, {"int32", "i32"}, {"int16", "i16"}, {"int8", "i8"},
        {"uint64", "u64"}, {"uint32", "u32"}, {"uint16", "u16"}, {"uint8", "u8"}, {"boolean", "u8"},
        {"DBF_DOUBLE", "f64"}, {"DBF_FLOAT", "f32"}, {"DBF_LONG", "i32"}, {"DBF_SHORT", "i16"},
        {"DBF_CHAR", "u8"}, {"DBF_ENUM", "u16"}};
    for(std::size_t i = 0; i < sizeof table / sizeof table[0]; ++i)
        if(t == table[i][0])
            return table[i][1];
    return std::string();
}

std::size_t elementSize(const std::string& c)
{
    if(c == "f64" || c == "i64" || c == "u64") return 8;
    if(c == "f32" || c == "i32" || c == "u32") return 4;
    if(c == "i16" || c == "u16") return 2;
    if(c == "i8" || c == "u8") return 1;
    return 0;
}

// ---- Archive document ------------------------------------------------------------------

/** @brief Sample -> one line of JSON (the archive document of Archiver.h). */
std::string encodeDocument(const Sample& s)
{
    const int64_t ms = floorDiv(s.time, 1000000);
    const int64_t nsec = s.time - floorDiv(s.time, 1000000000) * 1000000000;
    std::string out;
    out.reserve(256 + s.numbers.size() * 12);
    out += "{\"t\":";
    jsonDate(out, ms);
    out += ",\"nsec\":";
    out += std::to_string(nsec);
    out += ",\"meta\":{\"pv\":";
    jsonQuote(out, s.pv);
    out += ",\"protocol\":";
    jsonQuote(out, s.protocol);
    out += ",\"archiver\":";
    jsonQuote(out, s.archiver);
    out += "},\"event\":";
    jsonQuote(out, s.event);
    if(!s.acquisition.empty())
    {
        out += ",\"acquisition\":";
        jsonQuote(out, s.acquisition);
    }
    if(!s.waveformRefJson.empty())
    {
        out += ",\"waveform\":";
        out += s.waveformRefJson;
    }
    if(s.kind != Sample::NONE)
    {
        out += ",\"value\":";
        out += s.valueJson();
    }
    if(!s.structureJson.empty())
    {
        out += ",\"structure\":";
        out += s.structureJson;
    }
    if(!s.typeId.empty())
    {
        out += ",\"type\":";
        jsonQuote(out, s.typeId);
    }
    if(s.hasAlarm)
    {
        out += ",\"severity\":";
        out += std::to_string(s.severity);
        out += ",\"status\":";
        out += std::to_string(s.status);
        out += ",\"message\":";
        jsonQuote(out, s.message);
    }
    if(!s.elementType.empty() && s.kind == Sample::NUMBER)
    {
        out += ",\"etype\":";
        jsonQuote(out, s.elementType);
    }
    out += ",\"received\":";
    jsonDate(out, s.receivedMs);
    out += ",\"time_source\":";
    out += s.iocTime ? "\"ioc\"" : "\"received\"";
    out += '}';
    return out;
}

/**
 * @brief Decode a parsed archive document into `s`.
 *
 * @return false with `error` when it is not one
 */
static bool decodeParsed(const JsonValue& root, Sample& s, std::string& error)
{
    if(root.type != JsonValue::OBJECT)
    {
        error = "an archive document must be a JSON object";
        return false;
    }
    s = Sample();
    const JsonValue* meta = root.get("meta");
    if(meta == 0 || meta->type != JsonValue::OBJECT)
    {
        error = "archive document without meta";
        return false;
    }
    s.pv = textOf(meta->get("pv"));
    s.protocol = textOf(meta->get("protocol"));
    s.archiver = textOf(meta->get("archiver"));
    if(s.pv.empty())
    {
        error = "archive document without meta.pv";
        return false;
    }
    int64_t ms = 0;
    const JsonValue* t = root.get("t");
    if(t == 0 || !extendedDate(*t, ms))
    {
        error = "archive document without a valid t";
        return false;
    }
    const JsonValue* nsec = root.get("nsec");
    double n;
    if(nsec != 0 && extendedNumber(*nsec, n) && std::isfinite(n) && n >= 0 && n < 1e9)
        s.time = floorDiv(ms, 1000) * 1000000000LL + static_cast<int64_t>(n);
    else
        s.time = ms * 1000000LL;
    s.event = textOf(root.get("event"));
    if(s.event.empty())
        s.event = "value";
    s.acquisition = textOf(root.get("acquisition"));
    if(const JsonValue* v = root.get("value"))
    {
        if(!readValue(*v, s, error))
            return false;
    }
    if(const JsonValue* st = root.get("structure"))
        s.structureJson = jsonText(*st);
    if(const JsonValue* wf = root.get("waveform"))
        s.waveformRefJson = jsonText(*wf);
    s.typeId = textOf(root.get("type"));
    if(s.kind == Sample::NUMBER)
        s.elementType = textOf(root.get("etype"));
    if(root.get("severity") != 0)
    {
        s.hasAlarm = true;
        s.severity = intOf(root.get("severity"), 0);
        s.status = intOf(root.get("status"), 0);
        s.message = textOf(root.get("message"));
    }
    int64_t received = ms;
    if(const JsonValue* r = root.get("received"))
        extendedDate(*r, received);
    s.receivedMs = received;
    s.iocTime = textOf(root.get("time_source")) == "ioc";
    return true;
}

/** @brief The reverse: one archive document -> Sample. */
bool decodeDocument(const std::string& json, Sample& s, std::string& error)
{
    JsonValue root;
    if(!parseJson(json, root, error))
    {
        error = "not valid JSON: " + error;
        return false;
    }
    return decodeParsed(root, s, error);
}

// ---- Snapshots ---------------------------------------------------------------------------

/** @brief A snapshot as JSON. */
std::string encodeSnapshot(const Snapshot& snap)
{
    std::string out = "{\"id\":";
    jsonQuote(out, snap.info.id);
    out += ",\"name\":";
    jsonQuote(out, snap.info.name);
    out += ",\"comment\":";
    jsonQuote(out, snap.info.comment);
    out += ",\"author\":";
    jsonQuote(out, snap.info.author);
    out += ",\"created\":\"";
    out += formatTime(snap.info.created);
    out += "\",\"created_ns\":";
    out += std::to_string(snap.info.created);
    out += ",\"at\":\"";
    out += formatTime(snap.info.at);
    out += "\",\"at_ns\":";
    out += std::to_string(snap.info.at);
    out += ",\"count\":";
    out += std::to_string(snap.values.size());
    out += ",\"missing\":[";
    for(std::size_t i = 0; i < snap.missing.size(); ++i)
    {
        if(i)
            out += ',';
        jsonQuote(out, snap.missing[i]);
    }
    out += "],\"values\":[";
    for(std::size_t i = 0; i < snap.values.size(); ++i)
    {
        if(i)
            out += ',';
        out += encodeDocument(snap.values[i]);
    }
    out += "]}";
    return out;
}

/** @brief A time from `nsKey` (nanoseconds) or `isoKey` (ISO 8601). */
static int64_t snapshotTime(const JsonValue& root, const char* nsKey, const char* isoKey)
{
    double n;
    const JsonValue* v = root.get(nsKey);
    if(v != 0 && extendedNumber(*v, n) && std::isfinite(n))
    {
        /* Numbers above 2^53 lose the last digits in a double; re-read the text
         * when the parser kept it (it does not), so prefer the ISO form then. */
        if(std::fabs(n) < 9.0e15)
            return static_cast<int64_t>(n);
    }
    TimeNs t = 0;
    const JsonValue* iso = root.get(isoKey);
    if(iso != 0 && iso->type == JsonValue::STRING && parseIso(iso->text, t))
        return t;
    return v != 0 && extendedNumber(*v, n) && std::isfinite(n) ? static_cast<int64_t>(n) : 0;
}

/**
 * @brief A snapshot from JSON.
 *
 * @return false with `error`
 */
bool decodeSnapshot(const std::string& json, Snapshot& snap, std::string& error)
{
    JsonValue root;
    if(!parseJson(json, root, error))
    {
        error = "snapshot is not valid JSON: " + error;
        return false;
    }
    if(root.type != JsonValue::OBJECT)
    {
        error = "a snapshot must be a JSON object";
        return false;
    }
    snap = Snapshot();
    snap.info.id = textOf(root.get("id"));
    if(snap.info.id.empty())
        snap.info.id = textOf(root.get("_id"));
    snap.info.name = textOf(root.get("name"));
    snap.info.comment = textOf(root.get("comment"));
    snap.info.author = textOf(root.get("author"));
    snap.info.created = snapshotTime(root, "created_ns", "created");
    snap.info.at = snapshotTime(root, "at_ns", "at");
    if(const JsonValue* m = root.get("missing"))
        for(std::size_t i = 0; i < m->items.size(); ++i)
            if(m->items[i].type == JsonValue::STRING)
                snap.missing.push_back(m->items[i].text);
    if(const JsonValue* list = root.get("values"))
    {
        const JsonValue* values = list;
        for(std::size_t i = 0; i < values->items.size(); ++i)
        {
            Sample s;
            if(!decodeParsed(values->items[i], s, error))
            {
                error = "snapshot value " + std::to_string(i) + ": " + error;
                return false;
            }
            snap.values.push_back(s);
        }
    }
    const JsonValue* values = root.get("values");
    snap.info.count = values != 0 ? snap.values.size() : static_cast<std::size_t>(std::max(0, intOf(root.get("count"), 0)));
    return true;
}

// ---- Time --------------------------------------------------------------------------------

/** @brief The current time in nanoseconds since the POSIX epoch. */
TimeNs nowNs()
{
    using namespace std::chrono;
    return duration_cast<nanoseconds>(system_clock::now().time_since_epoch()).count();
}

bool parseTime(const std::string& textIn, TimeNs& out, std::string& error)
{
    std::string text = textIn;
    while(!text.empty() && text[0] == ' ')
        text.erase(0, 1);
    while(!text.empty() && text[text.size() - 1] == ' ')
        text.erase(text.size() - 1);
    if(text.empty())
    {
        error = "empty time";
        return false;
    }
    if(text.compare(0, 3, "now") == 0 || text[0] == '-')
    {
        std::string rest = text.compare(0, 3, "now") == 0 ? text.substr(3) : text;
        TimeNs base = nowNs();
        if(rest.empty())
        {
            out = base;
            return true;
        }
        char* end = 0;
        const double amount = std::strtod(rest.c_str(), &end);
        if(end == rest.c_str() || amount > 0 || (rest[0] != '-' && rest[0] != '+'))
        {
            error = "relative time must look like now-10m, now-2h, -3600";
            return false;
        }
        double unit = 1.0;
        const std::string suffix = end;
        if(suffix.empty() || suffix == "s")
            unit = 1.0;
        else if(suffix == "m")
            unit = 60.0;
        else if(suffix == "h")
            unit = 3600.0;
        else if(suffix == "d")
            unit = 86400.0;
        else
        {
            error = "relative time unit must be s, m, h or d";
            return false;
        }
        out = base + static_cast<TimeNs>(amount * unit * 1e9);
        return true;
    }
    bool numeric = true;
    for(std::size_t i = 0; i < text.size(); ++i)
        if(!(std::isdigit(static_cast<unsigned char>(text[i])) || text[i] == '.'))
            numeric = false;
    if(numeric)
    {
        const std::size_t dot = text.find('.');
        const int64_t whole = std::strtoll(text.substr(0, dot).c_str(), 0, 10);
        int64_t frac = 0;
        if(dot != std::string::npos)
        {
            std::string digits = text.substr(dot + 1, 9);
            while(digits.size() < 9)
                digits += '0';
            frac = std::strtoll(digits.c_str(), 0, 10);
        }
        out = whole * 1000000000LL + frac;
        return true;
    }
    if(!parseIso(text, out))
    {
        error = "time '" + textIn + "' is not ISO 8601 (2026-12-06T08:15:30Z), seconds since 1970 or now-<n><s|m|h|d>";
        return false;
    }
    return true;
}

std::string formatTime(TimeNs t)
{
    const int64_t seconds = floorDiv(t, 1000000000);
    const int64_t nanos = t - seconds * 1000000000;
    std::time_t tt = static_cast<std::time_t>(seconds);
    std::tm utc;
    ::gmtime_r(&tt, &utc);
    char buf[64];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02dT%02d:%02d:%02d.%09lldZ", utc.tm_year + 1900, utc.tm_mon + 1,
                  utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec, static_cast<long long>(nanos));
    return buf;
}

// ---- Shared helpers ----------------------------------------------------------------------

/**
 * @brief A batch that failed half-way and was replayed from the spool may have
 *        been stored twice in part.
 *
 * Duplicates have the same time stamp, so only neighbours with an equal time
 * are compared (the list is time-ordered).
 */
void removeDuplicates(std::vector<Sample>& samples)
{
    std::vector<Sample> out;
    out.reserve(samples.size());
    for(std::size_t i = 0; i < samples.size(); ++i)
    {
        bool duplicate = false;
        /* Duplicates (a batch stored twice in part) have the same time; look
         * back over the run of equal times only. */
        for(std::size_t j = out.size(); j > 0 && out[j - 1].time == samples[i].time; --j)
        {
            const Sample& o = out[j - 1];
            if(o.event == samples[i].event && o.severity == samples[i].severity &&
               o.valueJson() == samples[i].valueJson())
            {
                duplicate = true;
                break;
            }
        }
        if(!duplicate)
            out.push_back(samples[i]);
    }
    samples.swap(out);
}

/**
 * @brief A readable, sortable id: the creation time in UTC plus a short hash,
 *        so two snapshots taken in the same second still differ.
 */
std::string newSnapshotId(TimeNs created)
{
    static uint64_t counter = 0;
    const int64_t seconds = floorDiv(created, 1000000000);
    std::time_t tt = static_cast<std::time_t>(seconds);
    std::tm utc;
    ::gmtime_r(&tt, &utc);
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%Y%m%dT%H%M%SZ", &utc);
    uint64_t h = 1469598103934665603ULL ^ static_cast<uint64_t>(nowNs()) ^ (++counter << 32);
    h *= 1099511628211ULL;
    h ^= h >> 29;
    char tail[16];
    std::snprintf(tail, sizeof tail, "%06llx", static_cast<unsigned long long>(h & 0xffffff));
    return std::string(stamp) + "-" + tail;
}

// ---- IArchiveStore defaults ---------------------------------------------------------------

/**
 * @brief Default implementations, used by stores that do not have a faster way.
 */
bool IArchiveStore::writeDocuments(const std::vector<std::string>& documents, std::string& error)
{
    std::vector<Sample> batch;
    batch.reserve(documents.size());
    for(std::size_t i = 0; i < documents.size(); ++i)
    {
        Sample s;
        std::string ignored;
        if(decodeDocument(documents[i], s, ignored))
            batch.push_back(s);
    }
    if(batch.empty())
        return true;
    return write(batch, error);
}

bool IArchiveStore::valuesAt(const std::vector<std::string>& pvs, TimeNs at, Snapshot& out, std::string& error)
{
    out = Snapshot();
    out.info.at = at;
    for(std::size_t i = 0; i < pvs.size(); ++i)
    {
        Sample s;
        bool found = false;
        if(!latest(pvs[i], at, s, found, error))
            return false;
        if(found)
            out.values.push_back(s);
        else
            out.missing.push_back(pvs[i]);
    }
    out.info.count = out.values.size();
    return true;
}

} // namespace db
} // namespace paras
