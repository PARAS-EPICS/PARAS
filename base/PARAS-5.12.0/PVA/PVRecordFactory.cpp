// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVRecordFactory.cpp
 * @brief Building a record's pvAccess structure from its .db definition: for
 *        each record type the Normative Type clients expect (NTScalar for
 *        ai/ao/longin, NTEnum for bi/bo/mbbi, NTScalarArray for waveforms,
 *        NTNDArray for images), with alarm, timeStamp, display, control and
 *        valueAlarm filled from the .db fields (EGU, PREC, HOPR/LOPR, HIHI
 *        ...).
 */
#include "PVRecordFactory.h"

#include <map>
#include "paras_config.h"
#if PARAS_RECORD_NDARRAY
#include "NTNDArray.h"
#endif
#include "PVALog.h"
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <cctype>
#include <cerrno>

#include "NTScalarType.h"
#include "PVValueConverter.h"

#include <cstdint>
#include <limits>
#include <string>
#include <vector>
#include <cmath>

namespace
{

std::string getField(
    const DBRecordDef& def,
    const std::string& name,
    const std::string& defaultValue = "")
{
    auto it = def.fields.find(name);

    if(it == def.fields.end())
        return defaultValue;

    return it->second;
}

/**
 * @brief Checked conversions of database text.
 *
 * A value that is not a number (or out of range, or not a recognised boolean)
 * is a load error that names the field and the text; it never escapes as an
 * exception (create() turns FieldError into a logged error and a failed
 * record).
 */
struct FieldError : std::runtime_error
{
    /** @brief The message says which field and which text. */
    explicit FieldError(const std::string& what) : std::runtime_error(what) {}
};

/** @brief `t` without leading and trailing blanks. */
std::string trimmedText(const std::string& t)
{
    const std::string::size_type b = t.find_first_not_of(" \t\r\n");
    if(b == std::string::npos)
        return std::string();
    return t.substr(b, t.find_last_not_of(" \t\r\n") - b + 1);
}

/**
 * @brief A field's text as a double: decimal, or hexadecimal with 0x.
 *
 * @throws FieldError when the text is empty, not a number or out of range
 */
double parseDoubleText(const std::string& raw, const std::string& field)
{
    const std::string t = trimmedText(raw);
    char* end = 0;
    errno = 0;
    double v;
    if(t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X'))
        v = static_cast<double>(std::strtoull(t.c_str() + 2, &end, 16));
    else
        v = std::strtod(t.c_str(), &end);
    if(t.empty() || end == t.c_str() || *end != '\0' || errno == ERANGE)
        throw FieldError("field '" + field + "': '" + raw + "' is not a number");
    return v;
}

/**
 * @brief A field's text as a 64-bit integer: decimal, or hexadecimal with 0x.
 *
 * @throws FieldError when the text is empty, not an integer or out of range
 */
int64_t parseInt64Text(const std::string& raw, const std::string& field)
{
    const std::string t = trimmedText(raw);
    char* end = 0;
    errno = 0;
    long long v;
    if(t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X'))
        v = static_cast<long long>(std::strtoull(t.c_str() + 2, &end, 16));
    else
        v = std::strtoll(t.c_str(), &end, 10);
    if(t.empty() || end == t.c_str() || *end != '\0' || errno == ERANGE)
        throw FieldError("field '" + field + "': '" + raw + "' is not an integer");
    return static_cast<int64_t>(v);
}

/**
 * @brief A field's text as a 32-bit integer (see parseInt64Text()).
 *
 * @throws FieldError also when the value does not fit 32 bits
 */
int32_t parseInt32Text(const std::string& raw, const std::string& field)
{
    const int64_t v = parseInt64Text(raw, field);
    if(v < -2147483648LL || v > 2147483647LL)
        throw FieldError("field '" + field + "': '" + raw + "' is out of the int32 range");
    return static_cast<int32_t>(v);
}

/**
 * @brief Booleans: 1/0, true/false, yes/no, on/off (any case); nothing else.
 */
bool parseBoolText(const std::string& raw, const std::string& field)
{
    std::string t = trimmedText(raw);
    for(std::size_t i = 0; i < t.size(); ++i)
        t[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(t[i])));
    if(t == "1" || t == "true" || t == "yes" || t == "on")
        return true;
    if(t == "0" || t == "false" || t == "no" || t == "off")
        return false;
    throw FieldError("field '" + field + "': '" + raw +
                     "' is not a boolean (1/0, true/false, yes/no, on/off)");
}

/**
 * @brief Fields consumed by the IOC itself rather than stored in a generic
 *        record's value: DTYP (device support), SCAN and EVNT (scanning),
 *        INP/OUT (device links), FLNK (forward link), TSE (timestamp source)
 *        and PINI (process at init).
 *
 * DTYP is never a value field. The others are treated as IOC fields only when
 * written without a type (field(SCAN, "1 second")); a typed field of the same
 * name (field(SCAN, int32, 3)) remains a user value field.
 */
bool isIocOwnedField(const DBRecordDef& def, const std::string& path)
{
    if(path == "DTYP")
        return true;
    if(path != "SCAN" && path != "INP" && path != "OUT" &&
       path != "FLNK" && path != "EVNT" && path != "TSE" &&
       path != "PINI")
        return false;
    return def.fieldTypes.find(path) == def.fieldTypes.end();
}

// ============================================================
// Structure Array test record
// Structure:
//     positions[]
//         x double
//         y double
//         z double
//     status int32
// ============================================================

/**
 * @brief Standard alarm (alarm_t) and timeStamp (time_t) at the top level of a
 *        structure record, as every normative type carries them.
 *
 * Without them clients see no alarm or time and the IOC has nowhere to stamp
 * the time. A field the database already defines under either name is left as
 * is. Call after the record's own fields are added, before assignOffsets().
 */
void addAlarmAndTimeStamp(TypeDef& type)
{
    TypeDef::Field* root = type.root();

    if(type.find("alarm") == 0)
    {
        TypeDef::Field* alarm = type.addStruct(root, "alarm", "alarm_t");
        type.addField(alarm, PVATypeCode::Int32, "severity");
        type.addField(alarm, PVATypeCode::Int32, "status");
        type.addField(alarm, PVATypeCode::String, "message");
    }

    if(type.find("timeStamp") == 0)
    {
        TypeDef::Field* timeStamp = type.addStruct(root, "timeStamp", "time_t");
        type.addField(timeStamp, PVATypeCode::Int64, "secondsPastEpoch");
        type.addField(timeStamp, PVATypeCode::Int32, "nanoseconds");
        type.addField(timeStamp, PVATypeCode::Int32, "userTag");
    }
}

/**
 * @brief Initial values: undefined until first processed, no timestamp yet.
 *
 * Only fields that exist with the standard types are touched.
 */
void initAlarmAndTimeStamp(PVRecord& record)
{
    const TypeDef::Field* sev = record.type.find("alarm.severity");
    const TypeDef::Field* msg = record.type.find("alarm.message");
    if(sev && sev->type == PVATypeCode::Int32 && msg && msg->type == PVATypeCode::String)
    {
        record.value.setInt32("alarm.severity", 0);
        record.value.setInt32("alarm.status", 2);
        record.value.setString("alarm.message", "UDF");
    }
    const TypeDef::Field* sec = record.type.find("timeStamp.secondsPastEpoch");
    if(sec && sec->type == PVATypeCode::Int64)
    {
        record.value.setInt64("timeStamp.secondsPastEpoch", 0);
        record.value.setInt32("timeStamp.nanoseconds", 0);
        record.value.setInt32("timeStamp.userTag", 0);
    }
}

/**
 * @brief Record type structureArray: a fixed demo schema, positions[] of {x y
 *        z} and a status.
 *
 * For your own schema use record type structure.
 */
bool createStructureArray(
    const DBRecordDef& def,
    PVRecord& record)
{
    record.dataType = PVDataType::StructureArray;

    TypeDef type(
        PVATypeCode::Struct,
        "structureArray");

    auto* root = type.root();

    // positions[]
    auto* positions =
        type.addStructArray(
            root,
            "positions",
            "position_t");

    type.addField(
        positions,
        PVATypeCode::Float64,
        "x");

    type.addField(
        positions,
        PVATypeCode::Float64,
        "y");

    type.addField(
        positions,
        PVATypeCode::Float64,
        "z");

    // status
    type.addField(
        root,
        PVATypeCode::Int32,
        "status");

    addAlarmAndTimeStamp(type);

    type.assignOffsets();

    record.type = std::move(type);
    initAlarmAndTimeStamp(record);

    // --------------------------------------------------------
    // Initial array values
    // --------------------------------------------------------

    record.value.setFloat64(
        "positions[0].x",
        1.0);

    record.value.setFloat64(
        "positions[0].y",
        2.0);

    record.value.setFloat64(
        "positions[0].z",
        3.0);

    record.value.setFloat64(
        "positions[1].x",
        10.0);

    record.value.setFloat64(
        "positions[1].y",
        20.0);

    record.value.setFloat64(
        "positions[1].z",
        30.0);

    record.value.setInt32(
        "status",
        1);

    return true;
}
// ---- NTScalar<double>: ai, ao ----
/**
 * @brief Field `name` of the record definition as a double, or `defaultValue`
 *        when it is not set.
 */
double getDoubleField(
    const DBRecordDef& def,
    const std::string& name,
    double defaultValue)
{
    const std::string value = getField(def, name);

    if(value.empty())
        return defaultValue;

    return parseDoubleText(value, name);
}

/**
 * @brief Display and control limits, as EPICS record support reports them
 * (get_graphic_double / get_control_double for VAL):
 *   display  = LOPR..HOPR for ai, ao, longin, longout
 *   control  = DRVL..DRVH for the output records (ao, longout), which have
 *              drive limits; LOPR..HOPR for the input records (ai, longin)
 * Fields not given in the database are 0, the EPICS default.
 */
struct LimitFields
{
    double displayLow, displayHigh, controlLow, controlHigh;
};

/**
 * @brief The display limits LOPR/HOPR, and the control limits: DRVL/DRVH for ao
 *        and longout, else the display limits again.
 */
LimitFields getLimitFields(const DBRecordDef& def)
{
    LimitFields l;
    l.displayLow  = getDoubleField(def, "LOPR", 0.0);
    l.displayHigh = getDoubleField(def, "HOPR", 0.0);
    const bool output = (def.type == "ao" || def.type == "longout");
    l.controlLow  = output ? getDoubleField(def, "DRVL", 0.0) : l.displayLow;
    l.controlHigh = output ? getDoubleField(def, "DRVH", 0.0) : l.displayHigh;
    return l;
}

/**
 * @brief An integer limit field of longin/longout, read like getDoubleField().
 */
int32_t getInt32LimitField(const DBRecordDef& def, const std::string& name)
{
    const double v = getDoubleField(def, name, 0.0);
    if(std::isnan(v)) return 0;
    if(v >= 2147483647.0) return 2147483647;
    if(v <= -2147483648.0) return -2147483647 - 1;
    return static_cast<int32_t>(v < 0 ? v - 0.5 : v + 0.5);
}

/**
 * @brief A menuAlarmSevr field (NO_ALARM/MINOR/MAJOR/INVALID or 0..3) as 0..3.
 */
int getSeverityField(
    const DBRecordDef& def,
    const std::string& name)
{
    const std::string value = getField(def, name, "0");

    /* EPICS menuAlarmSevr names, or the numeric value 0..3. */
    if(value.empty() || value == "NO_ALARM" || value == "0") return 0;
    if(value == "MINOR" || value == "1") return 1;
    if(value == "MAJOR" || value == "2") return 2;
    if(value == "INVALID" || value == "3") return 3;

    /* std::stoi used to throw here (uncaught: IOC abort on load) and
     * accepted values outside 0..3. An unknown severity now disables the
     * alarm level and is reported. */
    PVA_LOG(LogLevel::WARN,"Record %s: %s '%s' is not a valid alarm severity "
                "(NO_ALARM, MINOR, MAJOR, INVALID); using NO_ALARM",
                def.name.c_str(), name.c_str(), value.c_str());
    return 0;
}

/**
 * @brief An NTScalar double (ai, ao, calc, calcout, dfanout): value, alarm,
 *        timeStamp, and display, control and valueAlarm from EGU, PREC,
 *        HOPR/LOPR, DRVH/DRVL, HIHI/HIGH/LOW/LOLO and their severities.
 */
bool createNTScalarDouble(
    const DBRecordDef& def,
    PVRecord& record,
    PVRecordFactory::SchemaExtension extend = 0)
{
    record.dataType = PVDataType::Structure;

    record.type = TypeDef(
        PVATypeCode::Struct,
        "epics:nt/NTScalar:1.0");

    auto* root = record.type.root();

    // --------------------------------------------------------
    // value
    // --------------------------------------------------------
    record.type.addField(
        root, PVATypeCode::Float64, "value");

    // --------------------------------------------------------
    // alarm
    // --------------------------------------------------------
    auto* alarm = record.type.addStruct(
        root, "alarm", "alarm_t");

    record.type.addField(
        alarm, PVATypeCode::Int32, "severity");
    record.type.addField(
        alarm, PVATypeCode::Int32, "status");
    record.type.addField(
        alarm, PVATypeCode::String, "message");

    // --------------------------------------------------------
    // timeStamp
    // --------------------------------------------------------
    auto* timeStamp = record.type.addStruct(
        root, "timeStamp", "time_t");

    record.type.addField(
        timeStamp, PVATypeCode::Int64, "secondsPastEpoch");
    record.type.addField(
        timeStamp, PVATypeCode::Int32, "nanoseconds");
    record.type.addField(
        timeStamp, PVATypeCode::Int32, "userTag");

    // --------------------------------------------------------
    // display
    // --------------------------------------------------------
    auto* display = record.type.addStruct(
        root, "display", "");

    record.type.addField(
        display, PVATypeCode::Float64, "limitLow");
    record.type.addField(
        display, PVATypeCode::Float64, "limitHigh");
    record.type.addField(
        display, PVATypeCode::String, "description");
    record.type.addField(
        display, PVATypeCode::String, "units");
    record.type.addField(
        display, PVATypeCode::Int32, "precision");

    // display.form
    auto* form = record.type.addStruct(
        display, "form", "enum_t");

    record.type.addField(
        form, PVATypeCode::Int32, "index");
    record.type.addField(
        form, PVATypeCode::StringArray, "choices");

    // --------------------------------------------------------
    // control
    // --------------------------------------------------------
    auto* control = record.type.addStruct(
        root, "control", "");

    record.type.addField(
        control, PVATypeCode::Float64, "limitLow");
    record.type.addField(
        control, PVATypeCode::Float64, "limitHigh");
    record.type.addField(
        control, PVATypeCode::Float64, "minStep");

    // --------------------------------------------------------
    // valueAlarm schema
    // IMPORTANT: add all fields before assignOffsets().
    // --------------------------------------------------------
    auto* valueAlarm = record.type.addStruct(
        root, "valueAlarm", "");

    record.type.addField(
        valueAlarm, PVATypeCode::Bool, "active");
    record.type.addField(
        valueAlarm, PVATypeCode::Float64, "lowAlarmLimit");
    record.type.addField(
        valueAlarm, PVATypeCode::Float64, "lowWarningLimit");
    record.type.addField(
        valueAlarm, PVATypeCode::Float64, "highWarningLimit");
    record.type.addField(
        valueAlarm, PVATypeCode::Float64, "highAlarmLimit");
    record.type.addField(
        valueAlarm, PVATypeCode::Int32, "lowAlarmSeverity");
    record.type.addField(
        valueAlarm, PVATypeCode::Int32, "lowWarningSeverity");
    record.type.addField(
        valueAlarm, PVATypeCode::Int32, "highWarningSeverity");
    record.type.addField(
        valueAlarm, PVATypeCode::Int32, "highAlarmSeverity");
    record.type.addField(
        valueAlarm, PVATypeCode::Float64, "hysteresis");

    // Finalize the schema before setting any values.
    if(extend)
        extend(record.type, root);

    record.type.assignOffsets();

    // --------------------------------------------------------
    // Initial value
    // --------------------------------------------------------
    record.value.setFloat64(
        "value",
        parseDoubleText(getField(def, "VAL", "0"), "VAL"));

    // alarm status
    record.value.setInt32("alarm.severity", 0);
    record.value.setInt32("alarm.status", 2);
    record.value.setString("alarm.message", "UDF");

    // timeStamp
    record.value.setInt64("timeStamp.secondsPastEpoch", 0);
    record.value.setInt32("timeStamp.nanoseconds", 0);
    record.value.setInt32("timeStamp.userTag", 0);

    // display (LOPR/HOPR) and control (DRVL/DRVH or LOPR/HOPR)
    const LimitFields limits = getLimitFields(def);
    record.value.setFloat64("display.limitLow", limits.displayLow);
    record.value.setFloat64("display.limitHigh", limits.displayHigh);
    record.value.setString(
        "display.description", getField(def, "DESC"));
    record.value.setString(
        "display.units", getField(def, "EGU"));
    record.value.setInt32(
        "display.precision",
        parseInt32Text(getField(def, "PREC", "0"), "PREC"));

    record.value.setInt32("display.form.index", 0);
    record.value.setStringArray(
        "display.form.choices",
        {
            "Default",
            "String",
            "Binary",
            "Decimal",
            "Hex",
            "Exponential",
            "Engineering"
        });

    // control
    record.value.setFloat64("control.limitLow", limits.controlLow);
    record.value.setFloat64("control.limitHigh", limits.controlHigh);
    record.value.setFloat64("control.minStep", 0.0);

    // --------------------------------------------------------
    // valueAlarm initialisation from .db fields
    // --------------------------------------------------------
    const double nan =
        std::numeric_limits<double>::quiet_NaN();

    const double lolo = getDoubleField(def, "LOLO", nan);
    const double low  = getDoubleField(def, "LOW", nan);
    const double high = getDoubleField(def, "HIGH", nan);
    const double hihi = getDoubleField(def, "HIHI", nan);

    record.value.setFloat64(
        "valueAlarm.lowAlarmLimit", lolo);
    record.value.setFloat64(
        "valueAlarm.lowWarningLimit", low);
    record.value.setFloat64(
        "valueAlarm.highWarningLimit", high);
    record.value.setFloat64(
        "valueAlarm.highAlarmLimit", hihi);

    record.value.setInt32(
        "valueAlarm.lowAlarmSeverity",
        getSeverityField(def, "LLSV"));
    record.value.setInt32(
        "valueAlarm.lowWarningSeverity",
        getSeverityField(def, "LSV"));
    record.value.setInt32(
        "valueAlarm.highWarningSeverity",
        getSeverityField(def, "HSV"));
    record.value.setInt32(
        "valueAlarm.highAlarmSeverity",
        getSeverityField(def, "HHSV"));

    record.value.setFloat64(
        "valueAlarm.hysteresis",
        getDoubleField(def, "HYST", 0.0));

    const bool alarmConfigured =
        !std::isnan(lolo) ||
        !std::isnan(low)  ||
        !std::isnan(high) ||
        !std::isnan(hihi);

    record.value.setBool(
        "valueAlarm.active", alarmConfigured);

    return true;
}



// ============================================================
// NTScalar<int32>
// Used by: longin, longout
// ============================================================

/**
 * @brief longin and longout: an NTScalar with an int32 value, alarm, timeStamp,
 *        display, control and valueAlarm filled from the .db fields.
 */
bool createNTScalarInt32(
    const DBRecordDef& def,
    PVRecord& record)
{
    record.dataType = PVDataType::Structure;

    record.type =
        TypeDef(
            PVATypeCode::Struct,
            "epics:nt/NTScalar:1.0");

    auto* root = record.type.root();

    // value
    record.type.addField(
        root,
        PVATypeCode::Int32,
        "value");

    // alarm
    auto* alarm =
        record.type.addStruct(
            root,
            "alarm",
            "alarm_t");

    record.type.addField(
        alarm,
        PVATypeCode::Int32,
        "severity");

    record.type.addField(
        alarm,
        PVATypeCode::Int32,
        "status");

    record.type.addField(
        alarm,
        PVATypeCode::String,
        "message");

    // timeStamp
    auto* timeStamp =
        record.type.addStruct(
            root,
            "timeStamp",
            "time_t");

    record.type.addField(
        timeStamp,
        PVATypeCode::Int64,
        "secondsPastEpoch");

    record.type.addField(
        timeStamp,
        PVATypeCode::Int32,
        "nanoseconds");

    record.type.addField(
        timeStamp,
        PVATypeCode::Int32,
        "userTag");

    // display
    auto* display =
        record.type.addStruct(
            root,
            "display",
            "");

    record.type.addField(
        display,
        PVATypeCode::Int32,
        "limitLow");

    record.type.addField(
        display,
        PVATypeCode::Int32,
        "limitHigh");

    record.type.addField(
        display,
        PVATypeCode::String,
        "description");

    record.type.addField(
        display,
        PVATypeCode::String,
        "units");

    record.type.addField(
        display,
        PVATypeCode::Int32,
        "precision");

    // display.form
    auto* form =
        record.type.addStruct(
            display,
            "form",
            "enum_t");

    record.type.addField(
        form,
        PVATypeCode::Int32,
        "index");

    record.type.addField(
        form,
        PVATypeCode::StringArray,
        "choices");

    // control
    auto* control =
        record.type.addStruct(
            root,
            "control",
            "");

    record.type.addField(
        control,
        PVATypeCode::Int32,
        "limitLow");

    record.type.addField(
        control,
        PVATypeCode::Int32,
        "limitHigh");

    record.type.addField(
        control,
        PVATypeCode::Int32,
        "minStep");

    // valueAlarm
    auto* valueAlarm =
        record.type.addStruct(
            root,
            "valueAlarm",
            "");

    record.type.addField(
        valueAlarm,
        PVATypeCode::Bool,
        "active");

    record.type.addField(
        valueAlarm,
        PVATypeCode::Int32,
        "lowAlarmLimit");

    record.type.addField(
        valueAlarm,
        PVATypeCode::Int32,
        "lowWarningLimit");

    record.type.addField(
        valueAlarm,
        PVATypeCode::Int32,
        "highWarningLimit");

    record.type.addField(
        valueAlarm,
        PVATypeCode::Int32,
        "highAlarmLimit");

    record.type.addField(
        valueAlarm,
        PVATypeCode::Int32,
        "lowAlarmSeverity");

    record.type.addField(
        valueAlarm,
        PVATypeCode::Int32,
        "lowWarningSeverity");

    record.type.addField(
        valueAlarm,
        PVATypeCode::Int32,
        "highWarningSeverity");

    record.type.addField(
        valueAlarm,
        PVATypeCode::Int32,
        "highAlarmSeverity");

    record.type.addField(
        valueAlarm,
        PVATypeCode::Float64,
        "hysteresis");

    record.type.assignOffsets();

    // value
    record.value.setInt32(
        "value",
        parseInt32Text(getField(def, "VAL", "0"), "VAL"));

    // alarm
    record.value.setInt32(
        "alarm.severity",
        0);

    record.value.setInt32(
        "alarm.status",
        2);

    record.value.setString(
        "alarm.message",
        "UDF");

    // timeStamp
    record.value.setInt64(
        "timeStamp.secondsPastEpoch",
        0);

    record.value.setInt32(
        "timeStamp.nanoseconds",
        0);

    record.value.setInt32(
        "timeStamp.userTag",
        0);

    // display (LOPR/HOPR) and control (DRVL/DRVH or LOPR/HOPR)
    record.value.setInt32(
        "display.limitLow",
        getInt32LimitField(def, "LOPR"));

    record.value.setInt32(
        "display.limitHigh",
        getInt32LimitField(def, "HOPR"));

    record.value.setString(
        "display.description",
        getField(def, "DESC"));

    record.value.setString(
        "display.units",
        getField(def, "EGU"));

    record.value.setInt32(
        "display.precision",
        parseInt32Text(getField(def, "PREC", "0"), "PREC"));

    record.value.setInt32(
        "display.form.index",
        0);

    record.value.setStringArray(
        "display.form.choices",
        {
            "Default",
            "String",
            "Binary",
            "Decimal",
            "Hex",
            "Exponential",
            "Engineering"
        });

    // control
    const bool output = (def.type == "longout");
    record.value.setInt32(
        "control.limitLow",
        getInt32LimitField(def, output ? "DRVL" : "LOPR"));

    record.value.setInt32(
        "control.limitHigh",
        getInt32LimitField(def, output ? "DRVH" : "HOPR"));

    record.value.setInt32(
        "control.minStep",
        0);

    // valueAlarm: HIHI/HIGH/LOW/LOLO, their severities and HYST, as for
    // ai/ao; evaluated on every processing (RecordSupport/ValueAlarmSupport.h).
    const bool alarmConfigured =
        !getField(def, "LOLO").empty() || !getField(def, "LOW").empty() ||
        !getField(def, "HIGH").empty() || !getField(def, "HIHI").empty();

    record.value.setBool(
        "valueAlarm.active",
        alarmConfigured);

    record.value.setInt32(
        "valueAlarm.lowAlarmLimit",
        getInt32LimitField(def, "LOLO"));

    record.value.setInt32(
        "valueAlarm.lowWarningLimit",
        getInt32LimitField(def, "LOW"));

    record.value.setInt32(
        "valueAlarm.highWarningLimit",
        getInt32LimitField(def, "HIGH"));

    record.value.setInt32(
        "valueAlarm.highAlarmLimit",
        getInt32LimitField(def, "HIHI"));

    record.value.setInt32(
        "valueAlarm.lowAlarmSeverity",
        getSeverityField(def, "LLSV"));

    record.value.setInt32(
        "valueAlarm.lowWarningSeverity",
        getSeverityField(def, "LSV"));

    record.value.setInt32(
        "valueAlarm.highWarningSeverity",
        getSeverityField(def, "HSV"));

    record.value.setInt32(
        "valueAlarm.highAlarmSeverity",
        getSeverityField(def, "HHSV"));

    record.value.setFloat64(
        "valueAlarm.hysteresis",
        getDoubleField(def, "HYST", 0.0));

    return true;
}


// ============================================================
// NTEnum
// Used by: bi, bo
// ============================================================

/**
 * @brief bi, bo, mbbi and mbbo: an NTEnum (value.index and value.choices, the
 *        state names ZNAM/ONAM or ZRST..FFST), with alarm and timeStamp.
 */
bool createNTEnum(
    const DBRecordDef& def,
    PVRecord& record)
{
    record.dataType = PVDataType::Structure;

    TypeDef type(
        PVATypeCode::Struct,
        "epics:nt/NTEnum:1.0");

    auto* root = type.root();

    // value
    auto* value =
        type.addStruct(
            root,
            "value",
            "enum_t");

    type.addField(
        value,
        PVATypeCode::Int32,
        "index");

    type.addField(
        value,
        PVATypeCode::StringArray,
        "choices");

    // alarm
    auto* alarm =
        type.addStruct(
            root,
            "alarm",
            "alarm_t");

    type.addField(
        alarm,
        PVATypeCode::Int32,
        "severity");

    type.addField(
        alarm,
        PVATypeCode::Int32,
        "status");

    type.addField(
        alarm,
        PVATypeCode::String,
        "message");

    // timeStamp
    auto* timeStamp =
        type.addStruct(
            root,
            "timeStamp",
            "time_t");

    type.addField(
        timeStamp,
        PVATypeCode::Int64,
        "secondsPastEpoch");

    type.addField(
        timeStamp,
        PVATypeCode::Int32,
        "nanoseconds");

    type.addField(
        timeStamp,
        PVATypeCode::Int32,
        "userTag");

    // display
    auto* display =
        type.addStruct(
            root,
            "display",
            "");

    type.addField(
        display,
        PVATypeCode::String,
        "description");

    type.assignOffsets();

    record.type = std::move(type);

    // mbbi / mbbo: up to 16 states, ZRST..FFST; the choices run to the last
    // state with a string (EPICS get_enum_strs). VAL is the state index,
    // given as a number 0..15 or as one of the state strings.
    if(def.type == "mbbi" || def.type == "mbbo")
    {
        static const char* const names[16] = {
            "ZRST", "ONST", "TWST", "THST", "FRST", "FVST", "SXST", "SVST",
            "EIST", "NIST", "TEST", "ELST", "TVST", "TTST", "FTST", "FFST" };
        std::vector<std::string> states(16);
        size_t used = 0;
        for(size_t k = 0; k < 16; ++k)
        {
            states[k] = getField(def, names[k], "");
            if(!states[k].empty())
                used = k + 1;
        }
        states.resize(used);
        std::string val = getField(def, "VAL", "0");
        const std::string::size_type b = val.find_first_not_of(" \t\r\n");
        const std::string::size_type e = val.find_last_not_of(" \t\r\n");
        val = b == std::string::npos ? std::string() : val.substr(b, e - b + 1);
        int index = -1;
        for(size_t k = 0; k < states.size(); ++k)
            if(states[k] == val)
                index = static_cast<int>(k);
        if(index < 0)
        {
            char* end = 0;
            const long n = std::strtol(val.c_str(), &end, 10);
            if(val.empty() || *end != '\0' || n < 0 || n > 15)
            {
                PVA_LOG(LogLevel::ERROR,"PVRecordFactory: record '%s' (type %s): VAL '%s' is not a state index 0..15 or state string",
                            def.name.c_str(), def.type.c_str(), val.c_str());
                return false;
            }
            index = static_cast<int>(n);
        }
        record.value.setInt32("value.index", index);
        record.value.setStringArray("value.choices", states);
        record.value.setInt32("alarm.severity", 0);
        record.value.setInt32("alarm.status", 2);
        record.value.setString("alarm.message", "UDF");
        record.value.setInt64("timeStamp.secondsPastEpoch", 0);
        record.value.setInt32("timeStamp.nanoseconds", 0);
        record.value.setInt32("timeStamp.userTag", 0);
        record.value.setString("display.description", getField(def, "DESC"));
        return true;
    }

    // value: BI/BO are binary records, so accept only an exact 0 or 1.
    // Do not use stoi() here: it throws for malformed VAL and accepts a
    // numeric prefix such as "1.7" unless the consumed length is checked.
    std::string rawValue = getField(def, "VAL", "0");
    const std::string::size_type first = rawValue.find_first_not_of(" \t\r\n");
    const std::string::size_type last = rawValue.find_last_not_of(" \t\r\n");
    rawValue = first == std::string::npos ? std::string() :
               rawValue.substr(first, last - first + 1);
    if(rawValue != "0" && rawValue != "1")
    {
        PVA_LOG(LogLevel::ERROR,"PVRecordFactory: record '%s' (type %s): VAL '%s' is invalid; BI/BO requires exactly 0 or 1",
                    def.name.c_str(), def.type.c_str(), rawValue.c_str());
        return false;
    }
    record.value.setInt32("value.index", rawValue == "1" ? 1 : 0);

    // choices
    record.value.setStringArray(
        "value.choices",
        {
            getField(def, "ZNAM", "OFF"),
            getField(def, "ONAM", "ON")
        });

    // alarm
    record.value.setInt32(
        "alarm.severity",
        0);

    record.value.setInt32(
        "alarm.status",
        2);

    record.value.setString(
        "alarm.message",
        "UDF");

    // timeStamp
    record.value.setInt64(
        "timeStamp.secondsPastEpoch",
        0);

    record.value.setInt32(
        "timeStamp.nanoseconds",
        0);

    record.value.setInt32(
        "timeStamp.userTag",
        0);

    // display
    record.value.setString(
        "display.description",
        getField(def, "DESC"));

    return true;
}


// ============================================================
// NTScalar<string>
// Used by: stringin, stringout
// ============================================================

/**
 * @brief stringin and stringout: an NTScalar with a string value, alarm and
 *        timeStamp.
 */
bool createNTScalarString(
    const DBRecordDef& def,
    PVRecord& record)
{
    record.dataType = PVDataType::NTScalar;

    TypeDef type(
        PVATypeCode::Struct,
        "epics:nt/NTScalar:1.0");

    auto* root = type.root();

    // value
    type.addField(
        root,
        PVATypeCode::String,
        "value");

    // alarm
    auto* alarm =
        type.addStruct(
            root,
            "alarm",
            "alarm_t");

    type.addField(
        alarm,
        PVATypeCode::Int32,
        "severity");

    type.addField(
        alarm,
        PVATypeCode::Int32,
        "status");

    type.addField(
        alarm,
        PVATypeCode::String,
        "message");

    // timeStamp
    auto* timeStamp =
        type.addStruct(
            root,
            "timeStamp",
            "time_t");

    type.addField(
        timeStamp,
        PVATypeCode::Int64,
        "secondsPastEpoch");

    type.addField(
        timeStamp,
        PVATypeCode::Int32,
        "nanoseconds");

    type.addField(
        timeStamp,
        PVATypeCode::Int32,
        "userTag");

    // display
    auto* display =
        type.addStruct(
            root,
            "display",
            "");

    type.addField(
        display,
        PVATypeCode::String,
        "description");

    type.assignOffsets();

    record.type = std::move(type);

    // value
    record.value.setString(
        "value",
        getField(def, "VAL", ""));

    // alarm
    record.value.setInt32(
        "alarm.severity",
        0);

    record.value.setInt32(
        "alarm.status",
        2);

    record.value.setString(
        "alarm.message",
        "UDF");

    // timeStamp
    record.value.setInt64(
        "timeStamp.secondsPastEpoch",
        0);

    record.value.setInt32(
        "timeStamp.nanoseconds",
        0);

    record.value.setInt32(
        "timeStamp.userTag",
        0);

    // display
    record.value.setString(
        "display.description",
        getField(def, "DESC"));

    return true;
}

// ============================================================
// ntscalar
//
// Built via NTScalarType::build()/PVValueConverter, rather than
// the hand-rolled TypeDef used by createNTScalarDouble() above.
// This exercises the NTScalar/PVValueConverter code path from a
// .db definition instead of from hardcoded C++ (see old TEST:PV,
// TEST:PV1 setup in PVAProject.cpp).
//
// Fields:
//   VAL      double   value               (default 0)
//   DESC     string   display.description
//   EGU      string   display.units
//   PREC     int32    display.form.precision (only if FORM=1)
//   DISPLAY  0|1      include display substructure (default 1)
//   FORM     0|1      include display.form substructure (default 0)
//   CTRL     0|1      include control substructure (default 1)
//   VALARM   0|1      include valueAlarm substructure (default 1)
//
// alarm and timeStamp are always present (NTScalarType::build()
// does not make them optional), so they are always initialized.
// ============================================================

/**
 * @brief Record type "ntscalar": an NTScalar double whose optional parts are
 *        chosen with the fields DISPLAY, FORM, CTRL and VALARM (1 to include, 0
 *        to leave out).
 */
bool createNTScalar(
    const DBRecordDef& def,
    PVRecord& record)
{
    record.dataType = PVDataType::NTScalar;

    const bool useDisplay =
        getField(def, "DISPLAY", "1") != "0";

    const bool useForm =
        getField(def, "FORM", "0") != "0";

    const bool useControl =
        getField(def, "CTRL", "1") != "0";

    const bool useValueAlarm =
        getField(def, "VALARM", "1") != "0";

    record.type =
        NTScalarType::build(
            useDisplay,
            useForm,
            useControl,
            useValueAlarm);

    NTScalar& scalar = record.scalar;

    scalar.value =
        parseDoubleText(getField(def, "VAL", "0"), "VAL");

    // alarm (always present)
    scalar.alarmSeverity = 0;
    scalar.alarmStatus = 2;
    scalar.alarmMessage = "UDF";

    // timeStamp (always present)
    scalar.secondsPastEpoch = 0;
    scalar.nanoseconds = 0;
    scalar.userTag = 0;

    // display (only meaningful if DISPLAY=1, but harmless to fill in)
    scalar.displayLimitLow = 0.0;
    scalar.displayLimitHigh = 0.0;
    scalar.displayDescription = getField(def, "DESC");
    scalar.displayUnits = getField(def, "EGU");
    scalar.displayPrecision =
        parseInt32Text(getField(def, "PREC", "0"), "PREC");

    scalar.formIndex = 0;
    scalar.formChoices =
        {
            "Default",
            "String",
            "Binary",
            "Decimal",
            "Hex",
            "Exponential",
            "Engineering"
        };

    // control
    scalar.controlLimitLow = 0.0;
    scalar.controlLimitHigh = 0.0;
    scalar.controlMinStep = 0.0;

    // valueAlarm
    scalar.valueAlarmActive = false;
    scalar.lowAlarmLimit = 0.0;
    scalar.lowWarningLimit = 0.0;
    scalar.highWarningLimit = 0.0;
    scalar.highAlarmLimit = 0.0;
    scalar.lowAlarmSeverity = 0;
    scalar.lowWarningSeverity = 0;
    scalar.highWarningSeverity = 0;
    scalar.highAlarmSeverity = 0;
    scalar.hysteresis = 0.0;

    return PVValueConverter::fromNTScalar(
        scalar,
        record.value);
}

// ============================================================
// testStructure
// Fixed, flat structure:
//     temperature double
//     pressure    double
//     status      int32
//     message     string
//
// Same idea as buildTestStructureType() in TypeDef, but driven
// by field values coming from the .db file instead of the
// literals that used to be hardcoded in PVAProject.cpp for
// TEST:STRUCT.
// ============================================================

/**
 * @brief Record type "testStructure": a fixed example structure (temperature,
 *        pressure, status).
 */
bool createTestStructure(
    const DBRecordDef& def,
    PVRecord& record)
{
    record.dataType = PVDataType::Structure;

    record.type =
        TypeDef(
            PVATypeCode::Struct,
            "testStructure");

    auto* root = record.type.root();

    record.type.addField(
        root,
        PVATypeCode::Float64,
        "temperature");

    record.type.addField(
        root,
        PVATypeCode::Float64,
        "pressure");

    record.type.addField(
        root,
        PVATypeCode::Int32,
        "status");

    record.type.addField(
        root,
        PVATypeCode::String,
        "message");

    record.type.assignOffsets();

    record.value.setFloat64(
        "temperature",
        parseDoubleText(getField(def, "temperature", "0"), "temperature"));

    record.value.setFloat64(
        "pressure",
        parseDoubleText(getField(def, "pressure", "0"), "pressure"));

    record.value.setInt32(
        "status",
        parseInt32Text(getField(def, "status", "0"), "status"));

    record.value.setString(
        "message",
        getField(def, "message"));

    return true;
}

// ============================================================
// nestedStructure
// Fixed, nested structure:
//     position
//         x double
//         y double
//         z double
//     status int32
//
// Same idea as buildNestedStructureType() in TypeDef, but driven
// by field values coming from the .db file instead of the
// literals that used to be hardcoded in PVAProject.cpp for
// TEST:NESTED. Dotted field names (e.g. "position.x") are already
// accepted by the DBParser lexer as ordinary unquoted tokens, so
// no parser changes are needed:
//
//     field(position.x, 1.0)
// ============================================================

/**
 * @brief Record type "nestedStructure": a fixed example with a sub-structure
 *        (position.x/y/z and status).
 */
bool createNestedStructure(
    const DBRecordDef& def,
    PVRecord& record)
{
    record.dataType = PVDataType::Structure;

    record.type =
        TypeDef(
            PVATypeCode::Struct,
            "nestedStructure");

    auto* root = record.type.root();

    auto* position =
        record.type.addStruct(
            root,
            "position",
            "position");

    record.type.addField(
        position,
        PVATypeCode::Float64,
        "x");

    record.type.addField(
        position,
        PVATypeCode::Float64,
        "y");

    record.type.addField(
        position,
        PVATypeCode::Float64,
        "z");

    record.type.addField(
        root,
        PVATypeCode::Int32,
        "status");

    record.type.assignOffsets();

    record.value.setFloat64(
        "position.x",
        parseDoubleText(getField(def, "position.x", "0"), "position.x"));

    record.value.setFloat64(
        "position.y",
        parseDoubleText(getField(def, "position.y", "0"), "position.y"));

    record.value.setFloat64(
        "position.z",
        parseDoubleText(getField(def, "position.z", "0"), "position.z"));

    record.value.setInt32(
        "status",
        parseInt32Text(getField(def, "status", "0"), "status"));

    return true;
}

// ============================================================
// Generic "structure" record type
//
// Instead of a bespoke C++ function per shape (as
// createTestStructure()/createNestedStructure() above are),
// this builds the TypeDef schema AND the initial PVValue
// entirely from the .db file, for any field layout.
//
// Syntax (three-argument field form):
//
//     record(structure, NAME) {
//         field(field_path, field_type, field_value)
//         ...
//     }
//
// field_path
//     A dotted path, optionally with array indices, e.g.:
//         status
//         position.x
//         positions[0].x
//         positions[1].x
//     Nesting is inferred purely from the path: an intermediate
//     segment becomes a struct, or a struct-array if it carries
//     an index. Repeated indices of the same base name (e.g.
//     positions[0].x and positions[1].x) share one element
//     schema, as PVA structure-arrays require.
//
// field_type
//     One of: double, int32, int64, string, bool,
//             double[], string[]
//
// field_value
//     A literal for scalar types, or a comma-separated list
//     inside quotes for double[]/string[], e.g.
//     field(samples, double[], "1.0, 2.0, 3.0")
//
// Example - equivalent to the old, hardcoded TEST:NESTED:
//
//     record(structure, TEST:NESTED) {
//         field(position.x, double, 1.0)
//         field(position.y, double, 2.0)
//         field(position.z, double, 3.0)
//         field(status, int32, 1)
//     }
// ============================================================

/**
 * @brief The field type for a type name of field(NAME, TYPE, VALUE): double,
 *        int32, int64, string, bool, double[] or string[].
 *
 * @return false for any other name
 */
bool leafTypeFromString(
    const std::string& typeName,
    PVATypeCode& code)
{
    if(typeName == "double")   { code = PVATypeCode::Float64;     return true; }
    if(typeName == "int32")    { code = PVATypeCode::Int32;       return true; }
    if(typeName == "int64")    { code = PVATypeCode::Int64;       return true; }
    if(typeName == "string")   { code = PVATypeCode::String;      return true; }
    if(typeName == "bool")     { code = PVATypeCode::Bool;        return true; }
    if(typeName == "double[]") { code = PVATypeCode::DoubleArray; return true; }
    if(typeName == "string[]") { code = PVATypeCode::StringArray; return true; }

    return false;
}

/**
 * @brief "positions[0]" -> "positions", hadIndex = true
 * "status"       -> "status",    hadIndex = false
 */
std::string stripIndex(
    const std::string& segment,
    bool& hadIndex)
{
    size_t bracket = segment.find('[');

    hadIndex = (bracket != std::string::npos);

    return hadIndex ? segment.substr(0, bracket) : segment;
}

/**
 * @brief Array literal of double[] and string[] fields: items separated by commas,
 * blanks around an item ignored. An item may be written in double quotes,
 * then it may contain commas and \" (a quote); an empty text is an empty
 * array. Unbalanced quotes are an error.
 *     field(names, string[], "\"a,b\", c")   -> [ "a,b", "c" ]
 */
std::vector<std::string> splitList(const std::string& text, const std::string& field)
{
    std::vector<std::string> items;
    if(trimmedText(text).empty())
        return items;
    std::size_t p = 0;
    for(;;)
    {
        while(p < text.size() && (text[p] == ' ' || text[p] == '\t'))
            ++p;
        std::string item;
        if(p < text.size() && text[p] == '"')
        {
            ++p;
            bool closed = false;
            while(p < text.size())
            {
                if(text[p] == '\\' && p + 1 < text.size())
                {
                    item += text[p + 1];
                    p += 2;
                    continue;
                }
                if(text[p] == '"')
                {
                    closed = true;
                    ++p;
                    break;
                }
                item += text[p++];
            }
            if(!closed)
                throw FieldError("field '" + field + "': unbalanced '\"' in array '" + text + "'");
            while(p < text.size() && (text[p] == ' ' || text[p] == '\t'))
                ++p;
            if(p < text.size() && text[p] != ',')
                throw FieldError("field '" + field + "': text after a quoted item in '" + text + "'");
        }
        else
        {
            const std::size_t comma = text.find(',', p);
            item = trimmedText(text.substr(p, comma == std::string::npos ? std::string::npos : comma - p));
            p = comma == std::string::npos ? text.size() : comma;
        }
        items.push_back(item);
        if(p >= text.size())
            break;
        ++p;   // the comma
    }
    return items;
}

/**
 * @brief Walk (and create as needed) the schema nodes for one dotted /
 *        bracketed field path, e.g. "positions[0].x".
 *
 * Array indices are stripped before comparing against `built` so that every
 * index of the same array shares one element schema.
 */
bool ensureSchemaPath(
    TypeDef& type,
    std::map<std::string, TypeDef::Field*>& built,
    const std::string& fullPath,
    PVATypeCode leafType,
    const std::string& recordName)
{
    TypeDef::Field* current = type.root();
    std::string canonicalSoFar;

    size_t start = 0;

    while(true)
    {
        size_t dot = fullPath.find('.', start);
        bool isLast = (dot == std::string::npos);

        std::string segment =
            fullPath.substr(
                start,
                isLast ? std::string::npos : dot - start);

        bool hadIndex = false;
        std::string baseName = stripIndex(segment, hadIndex);

        if(baseName.empty())
        {
            PVA_LOG(LogLevel::ERROR,
                         "PVRecordFactory: record '%s': "
                         "malformed field path '%s'",
                         recordName.c_str(),
                         fullPath.c_str());

            return false;
        }

        canonicalSoFar =
            canonicalSoFar.empty()
                ? baseName
                : canonicalSoFar + "." + baseName;

        auto it = built.find(canonicalSoFar);

        if(it != built.end())
        {
            current = it->second;
        }
        else
        {
            TypeDef::Field* next = nullptr;

            if(isLast)
            {
                next = type.addField(current, leafType, baseName);
            }
            else if(hadIndex)
            {
                next = type.addStructArray(
                    current, baseName, baseName + "_t");
            }
            else
            {
                next = type.addStruct(current, baseName, baseName);
            }

            built[canonicalSoFar] = next;
            current = next;
        }

        if(isLast)
            break;

        start = dot + 1;
    }

    return true;
}

/**
 * @brief Schema validation of a generic structure record, before any TypeDef
 *        field is created.
 *
 * Every typed field path must follow
 *
 *     path    = segment { "." segment }
 *     segment = name [ "[" digits "]" ]      (no index on the last segment)
 *     name    = letter-or-_ { letter, digit, _ }
 *
 * and the paths must describe one consistent schema (index-stripped):
 *   - a name is either a leaf or a structure, never both
 *     ("position" and "position.x");
 *   - a structure is either a structure array (indexed) or a plain
 *     structure, never both ("p[0].x" and "p.y");
 *   - every element of a structure array has the same leaf types
 *     ("p[0].x" double and "p[1].x" int32 are rejected).
 */
bool parsePathSegment(const std::string& seg, std::string& name, bool& indexed)
{
    std::size_t i = 0;
    if(seg.empty() || !(std::isalpha(static_cast<unsigned char>(seg[0])) || seg[0] == '_'))
        return false;
    while(i < seg.size() && (std::isalnum(static_cast<unsigned char>(seg[i])) || seg[i] == '_'))
        ++i;
    name = seg.substr(0, i);
    indexed = false;
    if(i == seg.size())
        return true;
    if(seg[i] != '[')
        return false;
    std::size_t j = i + 1;
    while(j < seg.size() && std::isdigit(static_cast<unsigned char>(seg[j])))
        ++j;
    if(j == i + 1 || j >= seg.size() || seg[j] != ']' || j + 1 != seg.size())
        return false;
    indexed = true;
    return true;
}

/**
 * @brief Check the typed paths of a structure record before building it: a path
 *        cannot be a structure in one field() and a leaf or array in another.
 */
bool validateStructureSchema(const DBRecordDef& def)
{
    enum Kind { STRUCT, ARRAY, LEAF };
    struct Node { Kind kind; std::string type; std::string firstPath; };
    std::map<std::string, Node> schema;

    for(const auto& kv : def.fields)
    {
        const std::string& path = kv.first;
        if(isIocOwnedField(def, path))
            continue;
        auto typeIt = def.fieldTypes.find(path);
        if(typeIt == def.fieldTypes.end())
            continue;   // reported by the schema pass (no declared type)

        std::string canonical;
        std::size_t start = 0;
        for(;;)
        {
            const std::size_t dot = path.find('.', start);
            const bool last = dot == std::string::npos;
            const std::string seg = path.substr(start, last ? std::string::npos : dot - start);
            std::string name;
            bool indexed = false;
            if(!parsePathSegment(seg, name, indexed) || (last && indexed))
            {
                PVA_LOG(LogLevel::ERROR,
                        "PVRecordFactory: record '%s': field path '%s': malformed segment '%s' "
                        "(name[index] with a closed numeric index, no index on the last segment)",
                        def.name.c_str(), path.c_str(), seg.c_str());
                return false;
            }
            canonical = canonical.empty() ? name : canonical + "." + name;
            const Kind kind = last ? LEAF : (indexed ? ARRAY : STRUCT);
            auto it = schema.find(canonical);
            if(it == schema.end())
            {
                Node n;
                n.kind = kind;
                n.type = last ? typeIt->second : std::string();
                n.firstPath = path;
                schema[canonical] = n;
            }
            else if(it->second.kind != kind)
            {
                static const char* const kinds[] = { "a structure", "a structure array", "a leaf" };
                PVA_LOG(LogLevel::ERROR,
                        "PVRecordFactory: record '%s': '%s' is %s in field '%s' but %s in field '%s'",
                        def.name.c_str(), canonical.c_str(), kinds[it->second.kind],
                        it->second.firstPath.c_str(), kinds[kind], path.c_str());
                return false;
            }
            else if(last && it->second.type != typeIt->second)
            {
                PVA_LOG(LogLevel::ERROR,
                        "PVRecordFactory: record '%s': '%s' has type %s in field '%s' but %s in field '%s'",
                        def.name.c_str(), canonical.c_str(), it->second.type.c_str(),
                        it->second.firstPath.c_str(), typeIt->second.c_str(), path.c_str());
                return false;
            }
            if(last)
                break;
            start = dot + 1;
        }
    }
    return true;
}

/**
 * @brief Record type structure: the schema and values come from typed field()
 *        entries (paths such as "a.b" and "p[0].x").
 *
 * Every path is validated first; then pass 1 builds the type, pass 2 sets the
 * values.
 */
bool createGenericStructure(
    const DBRecordDef& def,
    PVRecord& record)
{
    record.dataType = PVDataType::Structure;

    // Validate every path and the schema as a whole before building it.
    if(!validateStructureSchema(def))
        return false;

    record.type =
        TypeDef(
            PVATypeCode::Struct,
            def.name);

    // path (index-stripped) -> already-created schema Field
    std::map<std::string, TypeDef::Field*> built;

    // ----------------------------------------------------------
    // Pass 1: build the schema.
    // ----------------------------------------------------------
    for(const auto& kv : def.fields)
    {
        const std::string& path = kv.first;
        if(isIocOwnedField(def, path))
            continue;

        auto typeIt = def.fieldTypes.find(path);

        if(typeIt == def.fieldTypes.end())
        {
            PVA_LOG(LogLevel::ERROR,
                         "PVRecordFactory: record '%s': field "
                         "'%s' has no declared type - use "
                         "field(%s, TYPE, VALUE)",
                         def.name.c_str(),
                         path.c_str(),
                         path.c_str());

            return false;
        }

        PVATypeCode leafType;

        if(!leafTypeFromString(typeIt->second, leafType))
        {
            PVA_LOG(LogLevel::ERROR,
                         "PVRecordFactory: record '%s': unknown "
                         "field type '%s' for field '%s'",
                         def.name.c_str(),
                         typeIt->second.c_str(),
                         path.c_str());

            return false;
        }

        if(!ensureSchemaPath(
               record.type, built, path, leafType, def.name))
        {
            return false;
        }
    }

    addAlarmAndTimeStamp(record.type);

    record.type.assignOffsets();
    initAlarmAndTimeStamp(record);

    // ----------------------------------------------------------
    // Pass 2: set the initial values now that every path in the
    // schema is known to exist.
    // ----------------------------------------------------------
    for(const auto& kv : def.fields)
    {
        const std::string& path = kv.first;
        if(isIocOwnedField(def, path))
            continue;
        const std::string& raw = kv.second;
        const std::string& typeName = def.fieldTypes.at(path);

        bool ok = true;

        if(typeName == "double")
            ok = record.value.setFloat64(path, parseDoubleText(raw, path));
        else if(typeName == "int32")
            ok = record.value.setInt32(path, parseInt32Text(raw, path));
        else if(typeName == "int64")
            ok = record.value.setInt64(path, parseInt64Text(raw, path));
        else if(typeName == "bool")
            ok = record.value.setBool(path, parseBoolText(raw, path));
        else if(typeName == "string")
            ok = record.value.setString(path, raw);
        else if(typeName == "double[]")
        {
            std::vector<double> values;

            for(const std::string& s : splitList(raw, path))
                values.push_back(parseDoubleText(s, path));

            ok = record.value.setDoubleArray(path, values);
        }
        else if(typeName == "string[]")
            ok = record.value.setStringArray(
                path, splitList(raw, path));

        if(!ok)
        {
            PVA_LOG(LogLevel::ERROR,
                         "PVRecordFactory: record '%s': failed "
                         "to set field '%s'",
                         def.name.c_str(),
                         path.c_str());

            return false;
        }
    }

    return true;
}

}

// ============================================================
// Waveform<double> and Waveform<string>
// EPICS waveform with FTVL=DOUBLE or FTVL=STRING (NTScalarArray of
// double or string; VAL: initial elements, comma separated)
// ============================================================

static bool createWaveformArray(
    const DBRecordDef& def,
    PVRecord& record,
    bool strings);

/**
 * @brief waveform and aao with FTVL DOUBLE: an NTScalarArray of doubles (see
 *        createWaveformArray()).
 */
bool  createWaveformDouble(
    const DBRecordDef& def,
    PVRecord& record)
{
    return createWaveformArray(def, record, false);
}

/** @brief waveform with FTVL STRING: an NTScalarArray of strings. */
bool  createWaveformString(
    const DBRecordDef& def,
    PVRecord& record)
{
    return createWaveformArray(def, record, true);
}

/**
 * @brief A waveform as NTScalarArray: NELM elements of the FTVL type (numbers,
 *        or strings when strings is true).
 */
static bool createWaveformArray(
    const DBRecordDef& def,
    PVRecord& record,
    bool strings)
{
    record.dataType = PVDataType::Structure;

    const std::string nelmText = getField(def, "NELM", "0");
    try
    {
        record.maxArrayElements = static_cast<size_t>(std::stoul(nelmText));
    }
    catch(...)
    {
        return false;
    }

    record.type =
        TypeDef(
            PVATypeCode::Struct,
            "epics:nt/NTScalarArray:1.0");

    auto* root =
        record.type.root();

    // --------------------------------------------------------
    // value
    // --------------------------------------------------------

    record.type.addField(
        root,
        strings ? PVATypeCode::StringArray : PVATypeCode::DoubleArray,
        "value");

    // --------------------------------------------------------
    // alarm
    // --------------------------------------------------------

    auto* alarm =
        record.type.addStruct(
            root,
            "alarm",
            "alarm_t");

    record.type.addField(
        alarm,
        PVATypeCode::Int32,
        "severity");

    record.type.addField(
        alarm,
        PVATypeCode::Int32,
        "status");

    record.type.addField(
        alarm,
        PVATypeCode::String,
        "message");

    // --------------------------------------------------------
    // timeStamp
    // --------------------------------------------------------

    auto* timeStamp =
        record.type.addStruct(
            root,
            "timeStamp",
            "time_t");

    record.type.addField(
        timeStamp,
        PVATypeCode::Int64,
        "secondsPastEpoch");

    record.type.addField(
        timeStamp,
        PVATypeCode::Int32,
        "nanoseconds");

    record.type.addField(
        timeStamp,
        PVATypeCode::Int32,
        "userTag");

    // --------------------------------------------------------
    // display
    // --------------------------------------------------------

    auto* display =
        record.type.addStruct(
            root,
            "display",
            "");

    record.type.addField(
        display,
        PVATypeCode::Float64,
        "limitLow");

    record.type.addField(
        display,
        PVATypeCode::Float64,
        "limitHigh");

    record.type.addField(
        display,
        PVATypeCode::String,
        "description");

    record.type.addField(
        display,
        PVATypeCode::String,
        "units");

    record.type.addField(
        display,
        PVATypeCode::Int32,
        "precision");

    // --------------------------------------------------------
    // display.form
    // --------------------------------------------------------

    auto* form =
        record.type.addStruct(
            display,
            "form",
            "enum_t");

    record.type.addField(
        form,
        PVATypeCode::Int32,
        "index");

    record.type.addField(
        form,
        PVATypeCode::StringArray,
        "choices");

    // --------------------------------------------------------
    // control
    // --------------------------------------------------------

    auto* control =
        record.type.addStruct(
            root,
            "control",
            "");

    record.type.addField(
        control,
        PVATypeCode::Float64,
        "limitLow");

    record.type.addField(
        control,
        PVATypeCode::Float64,
        "limitHigh");

    // --------------------------------------------------------
    // Assign offsets
    // --------------------------------------------------------

    record.type.assignOffsets();

    record.type.dump();

    // --------------------------------------------------------
    // Initial waveform value
    // --------------------------------------------------------

    std::vector<double> waveform;
    std::vector<std::string> texts;
    const std::string initialValues = getField(def, "VAL");
    if(!initialValues.empty())
    {
        size_t start = 0;
        while(start < initialValues.size())
        {
            const size_t comma = initialValues.find(',', start);
            const std::string token = initialValues.substr(
                start, comma == std::string::npos ? std::string::npos : comma - start);
            if(!token.empty())
            {
                if(strings)
                    texts.push_back(token);
                else
                {
                    try { waveform.push_back(std::stod(token)); }
                    catch(...) { return false; }
                }
            }
            if(comma == std::string::npos) break;
            start = comma + 1;
        }
    }
    if(record.maxArrayElements != 0 &&
       (strings ? texts.size() : waveform.size()) > record.maxArrayElements)
        return false;

    if(strings)
        record.value.setStringArray(
            "value",
            texts);
    else
        record.value.setDoubleArray(
            "value",
            waveform);

    // --------------------------------------------------------
    // alarm
    // --------------------------------------------------------

    record.value.setInt32(
        "alarm.severity",
        0);

    record.value.setInt32(
        "alarm.status",
        2);

    record.value.setString(
        "alarm.message",
        "UDF");

    // --------------------------------------------------------
    // timeStamp
    // --------------------------------------------------------

    record.value.setInt64(
        "timeStamp.secondsPastEpoch",
        0);

    record.value.setInt32(
        "timeStamp.nanoseconds",
        0);

    record.value.setInt32(
        "timeStamp.userTag",
        0);

    // --------------------------------------------------------
    // display
    // --------------------------------------------------------

    // LOPR/HOPR, as for ai (served on CA as .LOPR/.HOPR and DBR_CTRL)
    const LimitFields limits = getLimitFields(def);
    record.value.setFloat64("display.limitLow", limits.displayLow);
    record.value.setFloat64("display.limitHigh", limits.displayHigh);

    record.value.setString(
        "display.description",
        getField(def, "DESC"));

    record.value.setString(
        "display.units",
        getField(def, "EGU"));

    record.value.setInt32(
        "display.precision",
        parseInt32Text(getField(def, "PREC", "0"), "PREC"));

    record.value.setInt32(
        "display.form.index",
        0);

    record.value.setStringArray(
        "display.form.choices",
        {
            "Default",
            "String",
            "Binary",
            "Decimal",
            "Hex",
            "Exponential",
            "Engineering"
        });

    // --------------------------------------------------------
    // control
    // --------------------------------------------------------

    record.value.setFloat64("control.limitLow", limits.controlLow);
    record.value.setFloat64("control.limitHigh", limits.controlHigh);

    return true;
}
// ============================================================
// PVRecordFactory::create()
// ============================================================

#if PARAS_RECORD_NDARRAY
/**
 * @brief ndarray record -> epics:nt/NTNDArray:1.0.
 *   FTVL  element type: UCHAR (default), CHAR, SHORT, USHORT, LONG, ULONG,
 *         INT64, UINT64, FLOAT, DOUBLE
 *   DIMS  dimension sizes, fastest first, e.g. "640 480" (optional)
 *   NELM  maximum elements per frame (default: product of DIMS; 0 = no limit)
 *   DESC  descriptor
 * With DIMS the record starts with a zero frame of that shape.
 */
static bool createNTNDArray(const DBRecordDef& def, PVRecord& record)
{
    record.dataType = PVDataType::Structure;
    ntndarray::buildType(record.type);
    ntndarray::initValue(record.type, record.value);

    uint8_t code = 0x24;
    const std::string ftvl = getField(def, "FTVL", "UCHAR");
    if(!ntndarray::elementFromFtvl(ftvl, code))
    {
        PVA_LOG(LogLevel::ERROR, "Record %s: unsupported FTVL '%s' for ndarray\n", def.name.c_str(), ftvl.c_str());
        return false;
    }

    std::vector<int32_t> dims;
    std::string text = getField(def, "DIMS", "");
    for(std::size_t i = 0; i < text.size(); ++i)
        if(text[i] == ',') text[i] = ' ';
    const char* p = text.c_str();
    while(*p != '\0')
    {
        while(*p == ' ' || *p == '\t') ++p;
        if(*p == '\0') break;
        char* end = 0;
        const long size = std::strtol(p, &end, 10);
        if(end == p || size <= 0 || size > 1000000)
        {
            PVA_LOG(LogLevel::ERROR, "Record %s: invalid DIMS '%s'\n", def.name.c_str(), getField(def, "DIMS", "").c_str());
            return false;
        }
        dims.push_back(static_cast<int32_t>(size));
        p = end;
    }

    std::size_t product = dims.empty() ? 0 : 1;
    for(std::size_t i = 0; i < dims.size(); ++i)
        product *= static_cast<std::size_t>(dims[i]);
    const std::string nelm = getField(def, "NELM", "");
    record.maxArrayElements = nelm.empty() ? product : static_cast<std::size_t>(std::strtoul(nelm.c_str(), 0, 10));
    if(record.maxArrayElements != 0 && product > record.maxArrayElements)
    {
        PVA_LOG(LogLevel::ERROR, "Record %s: DIMS exceed NELM\n", def.name.c_str());
        return false;
    }

    std::vector<uint8_t> zeros(product * pvDataElementWidth(code), 0);
    ntndarray::Frame frame;
    frame.elementCode = code;
    frame.data = zeros.empty() ? 0 : &zeros[0];
    frame.bytes = zeros.size();
    frame.dims = dims;
    if(!ntndarray::setFrame(record.value, frame))
        return false;
    record.value.setString("descriptor", getField(def, "DESC", ""));
    record.value.setInt32("alarm.severity", 0);
    record.value.setInt32("alarm.status", 0);
    record.value.setString("alarm.message", "");
    record.value.setString("display.units", getField(def, "EGU", ""));
    return true;
}
#endif

namespace
{
typedef std::map<std::string, PVRecordFactory::CreateFunction> CustomTypes;

/** @brief The record types added by registerRecordType(), by name. */
CustomTypes& customTypes()
{
    static CustomTypes types;
    return types;
}

/**
 * @brief Types create() handles itself; a registration may not shadow them.
 */
bool isBuiltInType(const std::string& type)
{
    static const char* const builtIn[] = {
        "ai", "ao", "longin", "longout", "bi", "bo", "stringin", "stringout",
        "mbbi", "mbbo", "mbbiDirect", "mbboDirect",
        "calc", "calcout", "fanout", "dfanout", "seq",
        "ndarray", "structureArray", "ntscalar", "testStructure",
        "nestedStructure", "structure", "waveform", "aao" };
    for(size_t i = 0; i < sizeof(builtIn) / sizeof(builtIn[0]); ++i)
        if(type == builtIn[i])
            return true;
    return false;
}
} // namespace

bool PVRecordFactory::isRegisteredType(const std::string& type)
{
    return customTypes().count(type) != 0;
}

/**
 * @brief Add a record type created by `create` (see the declaration in
 *        PVRecordFactory.h).
 */
bool PVRecordFactory::registerRecordType(const std::string& type, CreateFunction create)
{
    if(type.empty() || create == 0 || isBuiltInType(type))
        return false;
    return customTypes().insert(std::make_pair(type, create)).second;
}

bool PVRecordFactory::createAnalogScalar(const DBRecordDef& def, PVRecord& record,
                                         SchemaExtension extend)
{
    return createNTScalarDouble(def, record, extend);
}

std::string PVRecordFactory::field(const DBRecordDef& def, const std::string& name,
                                   const std::string& fallback)
{
    return getField(def, name, fallback);
}

/**
 * @brief Build a record's structure from its definition.
 *
 * This is the exception boundary: a bad field value is reported with the record
 * and field, and the record does not load; nothing escapes into the IOC.
 */
bool PVRecordFactory::create(const DBRecordDef& def, PVRecord& record)
{
    /* The exception boundary of the factory: a bad field value is reported
     * with the record and field, and the record fails to load; nothing
     * escapes into the IOC (which would abort it). */
    try
    {
        return createUnchecked(def, record);
    }
    catch(const std::exception& e)
    {
        PVA_LOG(LogLevel::ERROR, "PVRecordFactory: record '%s' (type %s): %s",
                def.name.c_str(), def.type.c_str(), e.what());
    }
    catch(...)
    {
        PVA_LOG(LogLevel::ERROR, "PVRecordFactory: record '%s' (type %s): invalid field value",
                def.name.c_str(), def.type.c_str());
    }
    return false;
}

/**
 * @brief The structure per record type: ai/ao NTScalar double, longin/longout
 *        NTScalar int, bi/bo/mbbi/mbbo NTEnum, calc/calcout/dfanout double,
 *        fanout/seq an unused integer, mbbiDirect/mbboDirect an integer (bits),
 *        waveforms NTScalarArray, and the structure types above.
 */
bool PVRecordFactory::createUnchecked(
    const DBRecordDef& def,
    PVRecord& record)
{
    record = PVRecord();

    record.name = def.name;
    for(std::map<std::string, std::string>::const_iterator f = def.fields.begin();
        f != def.fields.end(); ++f)
        record.fields[f->first] = f->second;
    record.deviceInput = getField(def, "INP");
    record.deviceOutput = getField(def, "OUT");

    // ai / ao
    if(def.type == "ai" || def.type == "ao")
        return createNTScalarDouble(def, record);

    // longin / longout
    if(def.type == "longin" || def.type == "longout")
        return createNTScalarInt32(def, record);

    // bi / bo, mbbi / mbbo
    if(def.type == "bi" || def.type == "bo" || def.type == "mbbi" || def.type == "mbbo")
        return createNTEnum(def, record);

    // calc / calcout / dfanout: a double value, with display and alarm limits
    if(def.type == "calc" || def.type == "calcout" || def.type == "dfanout")
        return createNTScalarDouble(def, record);

    // fanout / seq: an integer value (unused, as in EPICS)
    if(def.type == "fanout" || def.type == "seq")
        return createNTScalarInt32(def, record);

    // mbbiDirect / mbboDirect: an integer value (bits B0..B1F)
    if(def.type == "mbbiDirect" || def.type == "mbboDirect")
        return createNTScalarInt32(def, record);

    // stringin / stringout
    if(def.type == "stringin" || def.type == "stringout")
        return createNTScalarString(def, record);

    // Structure array test record
#if PARAS_RECORD_NDARRAY
    if(def.type == "ndarray")
        return createNTNDArray(def, record);
#endif

    if(def.type == "structureArray" && !def.fieldTypes.empty())
    {
        /* structureArray is a fixed test schema; typed fields are not used. */
        std::string ignored;
        for(std::map<std::string, std::string>::const_iterator f = def.fieldTypes.begin();
            f != def.fieldTypes.end(); ++f)
            ignored += (ignored.empty() ? "" : ", ") + f->first;
        PVA_LOG(LogLevel::WARN, "PVRecordFactory: record '%s': record type structureArray has a "
                "fixed schema (positions[] x y z, status); typed fields ignored: %s. For your own "
                "schema use record type structure with indexed paths (p[0].x)",
                def.name.c_str(), ignored.c_str());
    }
    if(def.type == "structureArray")
        return createStructureArray(def, record);

    // NTScalar built via NTScalarType/PVValueConverter
    if(def.type == "ntscalar")
        return createNTScalar(def, record);

    // Fixed flat test structure
    if(def.type == "testStructure")
        return createTestStructure(def, record);

    // Fixed nested test structure
    if(def.type == "nestedStructure")
        return createNestedStructure(def, record);

    // Generic structure: schema + values entirely driven by
    // the .db file's typed field() entries.
    if(def.type == "structure")
        return createGenericStructure(def, record);

    // Waveform
    // aao (array analog output) has the same value and fields as a waveform
    if(def.type == "waveform" || def.type == "aao")
    {
        const std::string ftvl =
            getField(def, "FTVL");

        if(ftvl == "DOUBLE")
            return createWaveformDouble(def, record);
        if(ftvl == "STRING" && def.type == "waveform")
            return createWaveformString(def, record);

        PVA_LOG(LogLevel::ERROR, "Record %s: FTVL '%s' is not supported for %s (DOUBLE%s)\n",
                def.name.c_str(), ftvl.c_str(), def.type.c_str(),
                def.type == "waveform" ? " or STRING" : "");
        return false;
    }

    // Record types added with registerRecordType().
    CustomTypes::const_iterator custom = customTypes().find(def.type);
    if(custom != customTypes().end())
        return custom->second(def, record);

    return false;
}
