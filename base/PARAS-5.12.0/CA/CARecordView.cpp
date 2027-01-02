// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file CARecordView.cpp
 * @brief How a record looks over Channel Access.
 *
 * CA has no structures: a channel is one field of one record, with a native DBR
 * type (DOUBLE, LONG, ENUM, STRING, CHAR ...) and an element count. This file
 * maps PARAS records to that view: VAL of an ai is DBR_DOUBLE with units and
 * limits, a bi is DBR_ENUM with its state names, .EGU is a string, .HIHI a
 * double, and so on, as an EPICS IOC serves them.
 */
#include "CARecordView.h"

#include "PARASIOC.h"
#include "PARASRecordInstance.h"
#include "PVDatabase.h"
#include "PVRecord.h"
#include "PVValue.h"
#include "PVRecordFactory.h"
#include "RecordFields.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace paras {
namespace ca {

namespace {

/** @brief epicsAlarmConditionStrings (STAT menu), in order. */
const char* const kConditions[] = {
    "NO_ALARM", "READ", "WRITE", "HIHI", "HIGH", "LOLO", "LOW", "STATE",
    "COS", "COMM", "TIMEOUT", "HWLIMIT", "CALC", "SCAN", "LINK", "SOFT",
    "BAD_SUB", "UDF", "DISABLE", "SIMM", "READ_ACCESS", "WRITE_ACCESS"
};
const int kConditionCount = sizeof kConditions / sizeof kConditions[0];
const int kConditionSoft = 15;

/**
 * @brief menuAlarmSevr (SEVR, HHSV ...
 *
 * LLSV).
 */
const char* const kSeverities[] = { "NO_ALARM", "MINOR", "MAJOR", "INVALID" };

/** @brief An EPICS field name and its FieldId. */
struct FieldName { const char* name; FieldId id; };
const FieldName kFields[] = {
    { "VAL", F_VAL },   { "DESC", F_DESC }, { "EGU", F_EGU },   { "PREC", F_PREC },
    { "HOPR", F_HOPR }, { "LOPR", F_LOPR }, { "DRVH", F_DRVH }, { "DRVL", F_DRVL },
    { "HIHI", F_HIHI }, { "HIGH", F_HIGH }, { "LOW", F_LOW },   { "LOLO", F_LOLO },
    { "HHSV", F_HHSV }, { "HSV", F_HSV },   { "LSV", F_LSV },   { "LLSV", F_LLSV },
    { "HYST", F_HYST }, { "SEVR", F_SEVR }, { "STAT", F_STAT }, { "NAME", F_NAME },
    { "RTYP", F_RTYP }, { "DTYP", F_DTYP }, { "ZNAM", F_ZNAM }, { "ONAM", F_ONAM },
    { "NELM", F_NELM }, { "NORD", F_NORD }
};

/**
 * @brief How a field kept in PVRecord::fields is read and written over CA: as a
 *        string, a long, a double, a severity name, or a LINR menu choice.
 */
enum StoreKind { SK_STRING = 0, SK_LONG = 1, SK_DOUBLE = 2, SK_SEVERITY = 3, SK_LINR = 4 };

const char* const kLinrStrings[] = { "NO CONVERSION", "SLOPE", "LINEAR" };

/** @brief True when `rtyp` is one of the `n` record types in `types`. */
bool isOneOf(const std::string& rtyp, const char* const* types, int n)
{
    for(int i = 0; i < n; ++i)
        if(rtyp == types[i])
            return true;
    return false;
}

/** @brief Fields kept in PVRecord::fields that CA serves, by record type. */
bool lookupStoreField(const std::string& name, const std::string& rtyp, int& kind)
{
    static const char* const analog[] = { "ai", "ao" };
    static const char* const mbb[] = { "mbbi", "mbbo" };
    static const char* const mbbAll[] = { "mbbi", "mbbo", "mbbiDirect", "mbboDirect" };
    static const char* const states[] = { "ZR", "ON", "TW", "TH", "FR", "FV", "SX", "SV",
                                          "EI", "NI", "TE", "EL", "TV", "TT", "FT", "FF" };
    static const char* const calcs[] = { "calc", "calcout" };
    static const char* const selects[] = { "fanout", "dfanout", "seq" };
    static const char* const inputs[] = { "ai", "longin", "bi", "mbbi", "mbbiDirect", "stringin" };
    static const char* const outputs[] = { "ao", "longout", "bo", "mbbo", "mbboDirect", "stringout",
                                           "calcout", "dfanout" };
    const bool hexIndexed = name.size() == 4 || name.size() == 3;   // LNK3, DO7, DLYA, DOLF
    if(isOneOf(rtyp, calcs, 2))
    {
        if(name.size() == 1 && name[0] >= 'A' && name[0] <= 'L') { kind = SK_DOUBLE; return true; }
        if(name.size() == 4 && name.compare(0, 3, "INP") == 0 && name[3] >= 'A' && name[3] <= 'L')
        { kind = SK_STRING; return true; }
        if(name == "CALC") { kind = SK_STRING; return true; }
        if(rtyp == "calcout" && (name == "OCAL" || name == "OOPT" || name == "DOPT"))
        { kind = SK_STRING; return true; }
        if(rtyp == "calcout" && (name == "OVAL" || name == "PVAL" || name == "ODLY"))
        { kind = SK_DOUBLE; return true; }
    }
    if(isOneOf(rtyp, selects, 3))
    {
        if(name == "SELN") { kind = SK_LONG; return true; }
        if(name == "SELM" || name == "SELL") { kind = SK_STRING; return true; }
        if(hexIndexed && name.compare(0, 3, "LNK") == 0 && rtyp != "dfanout") { kind = SK_STRING; return true; }
        if(rtyp == "seq" && name.compare(0, 3, "DOL") == 0 && name.size() == 4) { kind = SK_STRING; return true; }
        if(rtyp == "seq" && name.compare(0, 3, "DLY") == 0 && name.size() == 4) { kind = SK_DOUBLE; return true; }
        if(rtyp == "seq" && name.compare(0, 2, "DO") == 0 && name.size() == 3) { kind = SK_DOUBLE; return true; }
        if(rtyp == "dfanout" && name.size() == 4 && name.compare(0, 3, "OUT") == 0 &&
           name[3] >= 'A' && name[3] <= 'P') { kind = SK_STRING; return true; }
    }
    if(isOneOf(rtyp, inputs, 6) && name == "INP") { kind = SK_STRING; return true; }
    if(isOneOf(rtyp, outputs, 8) && (name == "OUT" || name == "DOL" || name == "OMSL"))
    { kind = SK_STRING; return true; }

    if(isOneOf(rtyp, analog, 2))
    {
        if(name == "RVAL" || name == "ROFF") { kind = SK_LONG; return true; }
        if(name == "ESLO" || name == "EOFF" || name == "ASLO" || name == "AOFF") { kind = SK_DOUBLE; return true; }
        if(name == "LINR") { kind = SK_LINR; return true; }
    }
    if(isOneOf(rtyp, mbbAll, 4) &&
       (name == "RVAL" || name == "NOBT" || name == "MASK" || name == "SHFT"))
    {
        kind = SK_LONG;
        return true;
    }
    if((rtyp == "bi" || rtyp == "bo") && (name == "ZSV" || name == "OSV" || name == "COSV"))
    {
        kind = SK_SEVERITY;
        return true;
    }
    if(isOneOf(rtyp, mbb, 2))
    {
        if(name == "UNSV" || name == "COSV") { kind = SK_SEVERITY; return true; }
        if(name.size() == 4)
            for(int k = 0; k < 16; ++k)
                if(name.compare(0, 2, states[k]) == 0)
                {
                    const std::string tail = name.substr(2);
                    if(tail == "ST") { kind = SK_STRING; return true; }
                    if(tail == "VL") { kind = SK_LONG; return true; }
                    if(tail == "SV") { kind = SK_SEVERITY; return true; }
                }
    }
    return false;
}

/**
 * @brief B0..B9, BA..BF, B10..B1F (EPICS mbbiDirect/mbboDirect bit fields).
 */
bool lookupBit(const std::string& name, int& bit)
{
    if(name.size() < 2 || name.size() > 3 || name[0] != 'B')
        return false;
    char* end = 0;
    const long n = std::strtol(name.c_str() + 1, &end, 16);
    if(*end != '\0' || n < 0 || n > 31)
        return false;
    bit = static_cast<int>(n);
    return true;
}

/**
 * @brief The FieldId of a field name (VAL, EGU, HIHI ...).
 *
 * @return false when CA does not serve it that way
 */
bool lookupField(const std::string& name, FieldId& id)
{
    for(std::size_t i = 0; i < sizeof kFields / sizeof kFields[0]; ++i)
    {
        if(name == kFields[i].name)
        {
            id = kFields[i].id;
            return true;
        }
    }
    return false;
}

/** @brief Any numeric leaf as a double; NaN if absent or not numeric. */
double number(const PVValue& v, const char* path)
{
    const PVValue::Node* n = v.find(path);
    if(n == 0)
        return std::numeric_limits<double>::quiet_NaN();
    switch(n->kind)
    {
    case PVValue::Kind::Float64: return n->float64Value;
    case PVValue::Kind::Int32:   return n->int32Value;
    case PVValue::Kind::Int64:   return static_cast<double>(n->int64Value);
    case PVValue::Kind::Bool:    return n->boolValue ? 1.0 : 0.0;
    default: return std::numeric_limits<double>::quiet_NaN();
    }
}

/**
 * @brief The number at `path` in a value tree, or `fallback` when it is missing
 *        or not a number.
 */
double numberOr(const PVValue& v, const char* path, double fallback)
{
    const double d = number(v, path);
    return std::isnan(d) ? fallback : d;
}

/** @brief The string at `path` in a value tree, or "". */
std::string text(const PVValue& v, const char* path)
{
    const PVValue::Node* n = v.find(path);
    return (n != 0 && n->kind == PVValue::Kind::String) ? n->stringValue : std::string();
}

/** @brief The enum state names (value.choices) of an NTEnum value, or null. */
const std::vector<std::string>* choices(const PVValue& v)
{
    const PVValue::Node* n = v.find("value.choices");
    return (n != 0 && n->kind == PVValue::Kind::StringArray) ? &n->stringArrayValue : 0;
}

/**
 * @brief How the record's value is served over CA: double, integer, enum,
 *        string or array, from the shape of its value field.
 */
RecordKind classify(const PVRecord& record)
{
    const PVValue::Node* n = record.value.find("value");
    if(n == 0)
        return KIND_NONE;
    switch(n->kind)
    {
    case PVValue::Kind::Float64:     return KIND_DOUBLE;
    case PVValue::Kind::Int32:       return KIND_LONG;
    case PVValue::Kind::DoubleArray: return KIND_DOUBLE_ARRAY;
    case PVValue::Kind::String:      return KIND_STRING;
    case PVValue::Kind::Structure:
        return (record.value.find("value.index") != 0 && choices(record.value) != 0)
               ? KIND_ENUM : KIND_NONE;
    default:
        return KIND_NONE;
    }
}

/**
 * @brief The DBR type of the VAL field for a record kind: LONG, ENUM, STRING or
 *        DOUBLE.
 */
uint16_t valueType(RecordKind kind)
{
    switch(kind)
    {
    case KIND_LONG:   return DBR_LONG;
    case KIND_ENUM:   return DBR_ENUM;
    case KIND_STRING: return DBR_STRING;
    default:          return DBR_DOUBLE;   // double, double array
    }
}

/** @brief True when the record's value has limit alarms (valueAlarm). */
bool hasValueAlarm(const PVRecord& r) { return r.value.find("valueAlarm") != 0; }
/**
 * @brief True when the record's value has display information (units, limits).
 */
bool hasDisplay(const PVRecord& r)    { return r.value.find("display.units") != 0; }

/**
 * @brief Native type of a field channel, or 0xFFFF if the record has no such
 *        field.
 */
uint16_t fieldType(FieldId f, RecordKind kind, const PVRecord& r, const std::string& rtyp)
{
    const uint16_t limitType = (kind == KIND_LONG) ? DBR_LONG : DBR_DOUBLE;
    const bool numeric = (kind == KIND_DOUBLE || kind == KIND_LONG || kind == KIND_DOUBLE_ARRAY);
    switch(f)
    {
    case F_VAL:  return valueType(kind);
    case F_DESC: case F_NAME: case F_RTYP: case F_DTYP:
        return DBR_STRING;
    case F_SEVR: case F_STAT:
        return DBR_ENUM;
    case F_EGU:
        return (numeric && hasDisplay(r)) ? DBR_STRING : 0xFFFF;
    case F_PREC:
        return ((kind == KIND_DOUBLE || kind == KIND_DOUBLE_ARRAY) && hasDisplay(r)) ? DBR_SHORT : 0xFFFF;
    case F_HOPR: case F_LOPR:
        return (numeric && r.value.find("display.limitHigh") != 0) ? limitType : 0xFFFF;
    case F_DRVH: case F_DRVL:
        return ((rtyp == "ao" || rtyp == "longout") && r.value.find("control.limitHigh") != 0)
               ? limitType : 0xFFFF;
    case F_HIHI: case F_HIGH: case F_LOW: case F_LOLO:
        return ((kind == KIND_DOUBLE || kind == KIND_LONG) && hasValueAlarm(r)) ? limitType : 0xFFFF;
    case F_HYST:
        return ((kind == KIND_DOUBLE || kind == KIND_LONG) && hasValueAlarm(r)) ? DBR_DOUBLE : 0xFFFF;
    case F_HHSV: case F_HSV: case F_LSV: case F_LLSV:
        return ((kind == KIND_DOUBLE || kind == KIND_LONG) && hasValueAlarm(r)) ? DBR_ENUM : 0xFFFF;
    case F_ZNAM: case F_ONAM:
        return (kind == KIND_ENUM) ? DBR_STRING : 0xFFFF;
    case F_NELM: case F_NORD:
        return (kind == KIND_DOUBLE_ARRAY) ? DBR_LONG : 0xFFFF;
    }
    return 0xFFFF;
}

/**
 * @brief An alarm limit as EPICS 7 reports it: NaN when its severity is
 *        NO_ALARM.
 */
double alarmLimit(const PVValue& v, const char* limit, const char* severity)
{
    return numberOr(v, severity, 0.0) > 0 ? number(v, limit)
                                          : std::numeric_limits<double>::quiet_NaN();
}

/**
 * @brief Fill the parts every DBR reply shares: severity, status (from the
 *        alarm message), time stamp and the record's units and limits.
 */
void fillCommon(const PVRecord& r, const std::string& rtyp, DbrSource& s)
{
    const int32_t severity = static_cast<int32_t>(numberOr(r.value, "alarm.severity", 0.0));
    s.severity = static_cast<int16_t>(severity);
    s.status = alarmConditionFromMessage(text(r.value, "alarm.message"), severity);
    s.secPastEpoch = epicsSeconds(static_cast<int64_t>(numberOr(r.value, "timeStamp.secondsPastEpoch", 0.0)));
    const double ns = numberOr(r.value, "timeStamp.nanoseconds", 0.0);
    s.nsec = (ns > 0 && ns < 1e9) ? static_cast<uint32_t>(ns) : 0;
    s.className = rtyp;
}

/**
 * @brief The value and its metadata (alarm, time, units, limits, enum strings)
 *        for a DBR reply.
 *
 * Without PREC, a number put to a string record is formatted with 6 digits, as
 * EPICS dbConvert does (3.25 -> "3.250000").
 */
void fillValue(const PVRecord& r, RecordKind kind, DbrSource& s)
{
    const PVValue& v = r.value;
    s.nativeType = valueType(kind);
    switch(kind)
    {
    case KIND_DOUBLE:
    case KIND_LONG:
        s.numbers.push_back(number(v, "value"));
        break;
    case KIND_ENUM:
        s.numbers.push_back(number(v, "value.index"));
        if(const std::vector<std::string>* c = choices(v))
            s.enumStrings = *c;
        break;
    case KIND_DOUBLE_ARRAY:
        s.numbers = v.find("value")->doubleArrayValue;
        break;
    case KIND_STRING:
        s.strings.push_back(text(v, "value"));
        break;
    case KIND_NONE:
        break;
    }

    s.units = text(v, "display.units");
    /* No PREC: doubles print with %g; a number put to a string record is
     * formatted with 6 digits, as EPICS dbConvert does for record types
     * without a precision (stringout: 3.25 -> "3.250000"). */
    const double prec = number(v, "display.precision");
    if(!std::isnan(prec))
        s.precision = static_cast<int16_t>(prec);
    else if(kind == KIND_DOUBLE || kind == KIND_DOUBLE_ARRAY)
        s.precision = -1;
    else
        s.precision = (kind == KIND_STRING) ? 6 : 0;
    s.lowerDisplay = numberOr(v, "display.limitLow", 0.0);
    s.upperDisplay = numberOr(v, "display.limitHigh", 0.0);
    s.lowerControl = numberOr(v, "control.limitLow", 0.0);
    s.upperControl = numberOr(v, "control.limitHigh", 0.0);
    s.lowerAlarm   = alarmLimit(v, "valueAlarm.lowAlarmLimit",    "valueAlarm.lowAlarmSeverity");
    s.lowerWarning = alarmLimit(v, "valueAlarm.lowWarningLimit",  "valueAlarm.lowWarningSeverity");
    s.upperWarning = alarmLimit(v, "valueAlarm.highWarningLimit", "valueAlarm.highWarningSeverity");
    s.upperAlarm   = alarmLimit(v, "valueAlarm.highAlarmLimit",   "valueAlarm.highAlarmSeverity");
}

/**
 * @brief A field other than VAL (.SEVR, .EGU, .HIHI, .SCAN, an App type's own
 *        field ...).
 */
void fillField(const PVRecord& r, const ChannelInfo& ch, const PARASRecordInstance* inst,
               DbrSource& s)
{
    const PVValue& v = r.value;
    s.nativeType = ch.nativeType;
    switch(ch.field)
    {
    case F_DESC: s.strings.push_back(text(v, "display.description")); break;
    case F_EGU:  s.strings.push_back(text(v, "display.units")); break;
    case F_NAME: s.strings.push_back(ch.record); break;
    case F_RTYP: s.strings.push_back(inst ? inst->type : std::string()); break;
    case F_DTYP: s.strings.push_back(inst ? inst->deviceType : std::string()); break;
    case F_PREC: s.numbers.push_back(numberOr(v, "display.precision", 0.0)); break;
    case F_HOPR: s.numbers.push_back(numberOr(v, "display.limitHigh", 0.0)); break;
    case F_LOPR: s.numbers.push_back(numberOr(v, "display.limitLow", 0.0)); break;
    case F_DRVH: s.numbers.push_back(numberOr(v, "control.limitHigh", 0.0)); break;
    case F_DRVL: s.numbers.push_back(numberOr(v, "control.limitLow", 0.0)); break;
    case F_HIHI: s.numbers.push_back(numberOr(v, "valueAlarm.highAlarmLimit", 0.0)); break;
    case F_HIGH: s.numbers.push_back(numberOr(v, "valueAlarm.highWarningLimit", 0.0)); break;
    case F_LOW:  s.numbers.push_back(numberOr(v, "valueAlarm.lowWarningLimit", 0.0)); break;
    case F_LOLO: s.numbers.push_back(numberOr(v, "valueAlarm.lowAlarmLimit", 0.0)); break;
    case F_HYST: s.numbers.push_back(numberOr(v, "valueAlarm.hysteresis", 0.0)); break;
    case F_HHSV: s.numbers.push_back(numberOr(v, "valueAlarm.highAlarmSeverity", 0.0)); break;
    case F_HSV:  s.numbers.push_back(numberOr(v, "valueAlarm.highWarningSeverity", 0.0)); break;
    case F_LSV:  s.numbers.push_back(numberOr(v, "valueAlarm.lowWarningSeverity", 0.0)); break;
    case F_LLSV: s.numbers.push_back(numberOr(v, "valueAlarm.lowAlarmSeverity", 0.0)); break;
    case F_SEVR: s.numbers.push_back(s.severity); break;
    case F_STAT: s.numbers.push_back(s.status); break;
    case F_ZNAM:
    case F_ONAM:
    {
        const std::vector<std::string>* c = choices(v);
        const std::size_t i = (ch.field == F_ZNAM) ? 0 : 1;
        s.strings.push_back((c != 0 && c->size() > i) ? (*c)[i] : std::string());
        break;
    }
    case F_NELM:
        s.numbers.push_back(r.maxArrayElements != 0 ? static_cast<double>(r.maxArrayElements)
                                                    : static_cast<double>(v.find("value")->doubleArrayValue.size()));
        break;
    case F_NORD:
        s.numbers.push_back(static_cast<double>(v.find("value")->doubleArrayValue.size()));
        break;
    case F_STORE:
        switch(ch.storeKind)
        {
        case SK_STRING:
            s.strings.push_back(fieldText(r, ch.storeField));
            break;
        case SK_LINR:
        {
            const std::string t = fieldText(r, ch.storeField, "NO CONVERSION");
            s.numbers.push_back(t == "SLOPE" || t == "1" ? 1 : (t == "LINEAR" || t == "2" ? 2 : 0));
            s.enumStrings.assign(kLinrStrings, kLinrStrings + 3);
            break;
        }
        case SK_SEVERITY:
        {
            const std::string t = fieldText(r, ch.storeField, "NO_ALARM");
            s.numbers.push_back(t == "MINOR" || t == "1" ? 1 : t == "MAJOR" || t == "2" ? 2
                                : t == "INVALID" || t == "3" ? 3 : 0);
            break;
        }
        default:
            s.numbers.push_back(fieldNumber(r, ch.storeField, 0.0));
            break;
        }
        break;
    case F_BIT:
        s.numbers.push_back((paras::bitsOf(numberOr(v, "value", 0.0)) >> ch.bit) & 1u);
        break;
    case F_PROC:
        s.numbers.push_back(0);
        break;
    case F_VAL:
        break;
    }

    if(ch.field == F_SEVR || ch.field == F_HHSV || ch.field == F_HSV ||
       ch.field == F_LSV || ch.field == F_LLSV ||
       (ch.field == F_STORE && ch.storeKind == SK_SEVERITY))
        s.enumStrings.assign(kSeverities, kSeverities + 4);
    else if(ch.field == F_STAT)
        s.enumStrings.assign(kConditions, kConditions + kConditionCount);
    if(ch.field == F_PREC)
        s.precision = 0;
}

} // namespace

/**
 * @brief CA sends the alarm as a condition number (STAT: HIHI, COMM, UDF ...);
 *        the PARAS record keeps it as the first word of alarm.message.
 */
int16_t alarmConditionFromMessage(const std::string& message, int32_t severity)
{
    if(message.empty())
        return 0;
    /* "COMM" or "COMM: detail" (device alarms carry the detail for PVA). */
    const std::string::size_type colon = message.find(':');
    const std::string condition = colon == std::string::npos ? message : message.substr(0, colon);
    for(int i = 0; i < kConditionCount; ++i)
        if(condition == kConditions[i])
            return static_cast<int16_t>(i);
    return severity > 0 ? kConditionSoft : 0;
}

/**
 * @brief CA time stamps count from the EPICS epoch, 1990-01-01, not 1970:
 *        subtract 631152000 seconds.
 */
uint32_t epicsSeconds(int64_t posixSeconds)
{
    const int64_t s = posixSeconds - static_cast<int64_t>(kEpicsEpochOffset);
    if(s <= 0)
        return 0;
    if(s > 0xFFFFFFFFLL)
        return 0xFFFFFFFFu;
    return static_cast<uint32_t>(s);
}

/** @brief A view on `database`, using `ioc` for puts and processing. */
CARecordView::CARecordView(PVDatabase& database, PARASIOC& ioc)
    : database_(database), ioc_(ioc)
{
}

/**
 * @brief Access security (IOC/AccessSecurity.h): the field is what follows the
 *        last '.' of the channel name (VAL without one); READ keeps only read
 *        access, NONE none.
 *
 * What describe() already refused stays refused.
 */
void CARecordView::applyAccessSecurity(const std::string& channelName, ChannelInfo& info,
                                       const std::string& user, const std::string& host) const
{
    std::string field = "VAL";
    if(!database_.exists(channelName))
    {
        const std::size_t dot = channelName.rfind('.');
        if(dot != std::string::npos)
            field = channelName.substr(dot + 1);
    }
    const int access = ioc_.access(info.record, field, user, host);
    if(access < 2)
        info.rights &= ~kAccessWrite;
    if(access < 1)
        info.rights &= ~kAccessRead;
}

/**
 * @brief What a channel name is: "REC" or "REC.VAL" the value, "REC.FIELD" one
 *        field.
 *
 * An App record type serves its own fields (bpm.KX), as EPICS CA serves every
 * field. Writable: VAL, PROC, calc A..L (processing the record, as pp(TRUE)),
 * SELN, DOn and DLYn of fanout/dfanout/seq, and the bits of mbbo/mbbiDirect.
 */
bool CARecordView::describe(const std::string& channelName, ChannelInfo& out) const
{
    std::string record = channelName;
    std::string field = "VAL";
    if(!database_.exists(record))
    {
        const std::size_t dot = channelName.rfind('.');
        if(dot == std::string::npos || dot == 0)
            return false;
        record = channelName.substr(0, dot);
        field = channelName.substr(dot + 1);
    }
    /* An alias serves its record under the record's own name, so reads,
     * writes and monitors all meet the record's events. */
    record = database_.canonicalName(record);
    PARASRecordInstance* inst = ioc_.findRecord(record);
    const std::string rtyp = inst ? inst->type : std::string();

    FieldId id;
    int storeKind = 0, bit = 0;
    bool appField = false;
    if(!lookupField(field, id))
    {
        if(lookupStoreField(field, rtyp, storeKind))
            id = F_STORE;
        else if((rtyp == "mbbiDirect" || rtyp == "mbboDirect") && lookupBit(field, bit))
            id = F_BIT;
        else if(field == "PROC")
            id = F_PROC;
        else if(PVRecordFactory::isRegisteredType(rtyp))
        {
            /* An App's record type: its own fields (bpm.KX), as EPICS CA
             * serves every field of every record type. Known from the
             * record's field table (set in the .db or by its support). */
            bool present = false, numeric = false;
            static_cast<const PVDatabase&>(database_).withRecord(record, [&](const PVRecord& r)
            {
                std::map<std::string, std::string>::const_iterator f = r.fields.find(field);
                present = f != r.fields.end();
                if(present)
                {
                    const std::string t = trimField(f->second);
                    char* end = 0;
                    std::strtod(t.c_str(), &end);
                    numeric = !t.empty() && end != t.c_str() && *end == '\0';
                }
            });
            if(!present)
                return false;
            id = F_STORE;
            storeKind = numeric ? SK_DOUBLE : SK_STRING;
            appField = true;
        }
        else
            return false;
    }

    bool ok = false;
    static_cast<const PVDatabase&>(database_).withRecord(record, [&](const PVRecord& r)
    {
        const RecordKind kind = classify(r);
        if(kind == KIND_NONE)
            return;
        uint16_t type;
        if(id == F_STORE)
            type = storeKind == SK_STRING ? DBR_STRING
                 : storeKind == SK_DOUBLE ? DBR_DOUBLE
                 : (storeKind == SK_SEVERITY || storeKind == SK_LINR) ? DBR_ENUM : DBR_LONG;
        else if(id == F_BIT || id == F_PROC)
            type = DBR_CHAR;
        else
            type = fieldType(id, kind, r, rtyp);
        if(type == 0xFFFF)
            return;
        out.record = record;
        out.field = id;
        out.kind = kind;
        out.nativeType = type;
        out.maxCount = 1;
        if(id == F_VAL && kind == KIND_DOUBLE_ARRAY)
        {
            const std::size_t n = r.maxArrayElements != 0
                                ? r.maxArrayElements
                                : r.value.find("value")->doubleArrayValue.size();
            out.maxCount = n > 0 ? static_cast<uint32_t>(n) : 1;
        }
        /* Writable kept fields: calc A..L (processes the record, as EPICS
         * pp(TRUE)), and SELN, DOn, DLYn of fanout/dfanout/seq. */
        const bool storeWritable = id == F_STORE && storeKind != SK_STRING &&
            (((rtyp == "calc" || rtyp == "calcout") && field.size() == 1) ||
             field == "SELN" ||
             (rtyp == "seq" && (field.compare(0, 2, "DO") == 0 || field.compare(0, 3, "DLY") == 0)));
        out.rights = kAccessRead |
                     ((id == F_VAL || id == F_PROC || storeWritable || (appField && storeKind == SK_DOUBLE) ||
                       (id == F_BIT && rtyp == "mbboDirect")) ? kAccessWrite : 0u);
        out.storeField = field;
        out.storeKind = storeKind;
        out.bit = bit;
        ok = true;
    });
    return ok;
}

/** @brief Read a channel under the record lock; returns the ECA status. */
uint32_t CARecordView::read(const ChannelInfo& ch, DbrSource& out) const
{
    out = DbrSource();
    PARASRecordInstance* inst = ioc_.findRecord(ch.record);
    const std::string rtyp = inst ? inst->type : std::string();
    bool ok = false;
    static_cast<const PVDatabase&>(database_).withRecord(ch.record, [&](const PVRecord& r)
    {
        if(classify(r) != ch.kind)
            return;
        fillCommon(r, rtyp, out);
        if(ch.field == F_VAL)
            fillValue(r, ch.kind, out);
        else
            fillField(r, ch, inst, out);
        ok = true;
    });
    return ok ? ECA_NORMAL : ECA_DISCONN;
}

uint32_t CARecordView::replyCount(const ChannelInfo& ch, const DbrSource& src,
                                  uint32_t requested) const
{
    if(requested != 0)
        return requested;
    const std::size_t have = src.elementCount();
    if(ch.field == F_VAL && ch.kind == KIND_DOUBLE_ARRAY)
        return static_cast<uint32_t>(have);
    return 1;
}

/**
 * @brief A CA put, converted to the field's type (numbers truncate to integers
 *        as dbConvert does); calc A..L and mbboDirect.Bn process the record.
 */
uint32_t CARecordView::write(const ChannelInfo& ch, uint16_t type, uint32_t count,
                             const uint8_t* payload, std::size_t len) const
{
    if((ch.rights & kAccessWrite) == 0)
        return ECA_NOWTACCESS;
    if(ch.field == F_PROC)
        return ioc_.processRecord(ch.record) ? ECA_NORMAL : ECA_PUTFAIL;
    if(ch.field == F_STORE)
    {
        DbrSource numberSource;
        numberSource.nativeType = DBR_DOUBLE;
        DbrPut fieldPut;
        const uint32_t decoded = decodePut(type, count, payload, len, numberSource, fieldPut);
        if(decoded != ECA_NORMAL)
            return decoded;
        const double number = fieldPut.numbers.at(0);
        bool found = false;
        database_.withRecord(ch.record, [&](PVRecord& r)
        {
            setFieldNumber(r, ch.storeField, number);
            found = true;
        });
        if(!found)
            return ECA_DISCONN;
        /* calc A..L are process-passive fields. */
        const PARASRecordInstance* inst = ioc_.findRecord(ch.record);
        if(ch.storeField.size() == 1 && inst != 0 && (inst->type == "calc" || inst->type == "calcout"))
            return ioc_.processRecord(ch.record) ? ECA_NORMAL : ECA_PUTFAIL;
        return ECA_NORMAL;
    }
    if(ch.field == F_BIT)
    {
        /* mbboDirect.Bn: set or clear one bit of VAL and process. */
        DbrSource bitSource;
        bitSource.nativeType = DBR_CHAR;
        DbrPut bitPut;
        const uint32_t decoded = decodePut(type, count, payload, len, bitSource, bitPut);
        if(decoded != ECA_NORMAL)
            return decoded;
        ChannelInfo val = ch;
        val.field = F_VAL;
        DbrSource current;
        const uint32_t status = read(val, current);
        if(status != ECA_NORMAL)
            return status;
        uint32_t word = paras::bitsOf(current.numbers.empty() ? 0.0 : current.numbers[0]);
        if(bitPut.numbers.at(0) != 0)
            word |= (1u << ch.bit);
        else
            word &= ~(1u << ch.bit);
        PVValue v;
        v.setInt32("value", static_cast<int32_t>(word));
        return ioc_.put(ch.record, v) ? ECA_NORMAL : ECA_PUTFAIL;
    }
    if(ch.field != F_VAL)
        return ECA_NOWTACCESS;

    DbrSource current;
    const uint32_t status = read(ch, current);
    if(status != ECA_NORMAL)
        return status;

    DbrPut put;
    const uint32_t decoded = decodePut(type, count, payload, len, current, put);
    if(decoded != ECA_NORMAL)
        return decoded;

    PVValue v;
    switch(ch.kind)
    {
    case KIND_DOUBLE:
        v.setFloat64("value", put.numbers.at(0));
        break;
    case KIND_LONG:
    {
        const double d = put.numbers.at(0);
        int32_t n;
        if(std::isnan(d)) n = 0;
        else if(d >= 2147483647.0) n = 2147483647;
        else if(d <= -2147483648.0) n = -2147483647 - 1;
        else n = static_cast<int32_t>(d);   // truncation, as dbConvert
        v.setInt32("value", n);
        break;
    }
    case KIND_ENUM:
    {
        const double d = put.numbers.at(0);
        if(std::isnan(d) || d < 0 || d != std::floor(d) || d > 65535)
            return ECA_PUTFAIL;
        v.setInt32("value.index", static_cast<int32_t>(d));
        break;
    }
    case KIND_DOUBLE_ARRAY:
    {
        std::vector<double> values(put.numbers);
        if(values.size() > ch.maxCount)
            values.resize(ch.maxCount);   // defensive: the server refuses count > NELM before this
        v.setDoubleArray("value", values);
        break;
    }
    case KIND_STRING:
        v.setString("value", put.strings.at(0));
        break;
    case KIND_NONE:
        return ECA_PUTFAIL;
    }
    return ioc_.put(ch.record, v) ? ECA_NORMAL : ECA_PUTFAIL;
}

} // namespace ca
} // namespace paras
