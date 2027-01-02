/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_VALUE_ALARM_SUPPORT_H
#define PARAS_VALUE_ALARM_SUPPORT_H

/**
 * @file ValueAlarmSupport.h
 * @brief Shared value-alarm (limit alarm) evaluation for numeric records.
 *
 * Two layers:
 *   selectValueAlarm()   - pure function: value + limits + previously
 *                          active level -> new alarm. No PVRecord access,
 *                          so any numeric record type (ai, longin, ...)
 *                          or device code can use it.
 *   evaluateValueAlarm() - reads the NTScalar valueAlarm/alarm fields of
 *                          a PVRecord, calls selectValueAlarm() and writes
 *                          alarm.severity/status/message back.
 *
 * Priority (most severe first): HIHI, LOLO, HIGH, LOW, NO_ALARM.
 *
 * Each level is tested once, in that order, and the first match wins. A
 * level matches if the value is beyond its limit, OR that same level was
 * the active alarm and the value is still within the hysteresis band:
 *
 *   HIHI: value >= HIHI,  or active HIHI and value >= HIHI - HYST
 *   LOLO: value <= LOLO,  or active LOLO and value <= LOLO + HYST
 *   HIGH: value >= HIGH,  or active HIGH and value >= HIGH - HYST
 *   LOW : value <= LOW,   or active LOW  and value <= LOW  + HYST
 *
 * Because hysteresis is folded into each level's own test, an active,
 * less severe alarm can never shadow a more severe condition (e.g. LOW
 * active and the value drops below LOLO -> LOLO). This is the EPICS
 * checkAlarms() structure for ai/longin/etc.
 *
 * Earlier PARAS code tested "is the previous alarm still held by
 * hysteresis?" for all four levels BEFORE any fresh limit test, so with
 * LOW active a value of -1.0 (below LOLO) stayed LOW/MINOR.
 *
 * A level is disabled when its limit is NaN (not configured) or its
 * severity is NO_ALARM (0), as in EPICS.
 *
 * Status codes are the existing PARAS values: HIHI 3, HIGH 4, LOLO 5,
 * LOW 6, NO_ALARM 0. Severity: 0 NO_ALARM, 1 MINOR, 2 MAJOR, 3 INVALID.
 */

#include "PVRecord.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <string>

namespace paras
{

/** @brief Which limit alarm is active, if any. */
enum class ValueAlarmLevel
{
    None,
    HiHi,
    LoLo,
    High,
    Low
};

/**
 * @brief The limit alarm settings of a record: the four limits (NaN: not set),
 *        their severities and the hysteresis.
 */
struct ValueAlarmLimits
{
    double lolo;        /* NaN = not configured */
    double low;
    double high;
    double hihi;
    int loloSeverity;   /* 0 = level disabled */
    int lowSeverity;
    int highSeverity;
    int hihiSeverity;
    double hysteresis;  /* negative or NaN treated as 0 */

    /** @brief No limits, no severities, no hysteresis. */
    ValueAlarmLimits()
        : lolo(std::numeric_limits<double>::quiet_NaN()),
          low(std::numeric_limits<double>::quiet_NaN()),
          high(std::numeric_limits<double>::quiet_NaN()),
          hihi(std::numeric_limits<double>::quiet_NaN()),
          loloSeverity(0), lowSeverity(0), highSeverity(0), hihiSeverity(0),
          hysteresis(0.0)
    {}
};

/**
 * @brief The outcome of a limit check: level, severity, status and message.
 */
struct ValueAlarmResult
{
    ValueAlarmLevel level;
    int severity;
    int status;
    const char* message;
};

/** @brief "HIHI", "LOLO", "HIGH", "LOW" or "NO_ALARM". */
inline const char* valueAlarmMessage(ValueAlarmLevel level)
{
    switch(level)
    {
    case ValueAlarmLevel::HiHi: return "HIHI";
    case ValueAlarmLevel::LoLo: return "LOLO";
    case ValueAlarmLevel::High: return "HIGH";
    case ValueAlarmLevel::Low:  return "LOW";
    default:                    return "NO_ALARM";
    }
}

/**
 * @brief The pvAccess alarm status for a level (value alarms are DEVICE, as
 *        QSRV; the condition is in the message).
 */
inline int valueAlarmStatus(ValueAlarmLevel level)
{
    switch(level)
    {
    /* pvAccess alarm status, as QSRV: value alarms are DEVICE (1); the
     * condition itself (HIHI, ...) is in alarm.message (AlarmStatus.h). */
    case ValueAlarmLevel::HiHi:
    case ValueAlarmLevel::High:
    case ValueAlarmLevel::LoLo:
    case ValueAlarmLevel::Low:  return 1;
    default:                    return 0;
    }
}

/** @brief Active level recorded in alarm.message by a previous evaluation. */
inline ValueAlarmLevel valueAlarmLevelFromMessage(const std::string& message)
{
    if(message == "HIHI") return ValueAlarmLevel::HiHi;
    if(message == "LOLO") return ValueAlarmLevel::LoLo;
    if(message == "HIGH") return ValueAlarmLevel::High;
    if(message == "LOW")  return ValueAlarmLevel::Low;
    return ValueAlarmLevel::None;
}

/**
 * @brief Pure evaluation.
 *
 * `value` must be finite (callers check). `previous` is the level active before
 * this evaluation; only that level gets the hysteresis band.
 */
inline ValueAlarmResult selectValueAlarm(double value,
                                         const ValueAlarmLimits& limits,
                                         ValueAlarmLevel previous)
{
    const double h =
        (std::isfinite(limits.hysteresis) && limits.hysteresis > 0.0)
            ? limits.hysteresis : 0.0;

    struct Level
    {
        ValueAlarmLevel id;
        double limit;
        int severity;
        bool upper;     /* true: alarm at/above limit; false: at/below */
    };

    /* Priority order: most severe first. */
    const Level levels[] =
    {
        { ValueAlarmLevel::HiHi, limits.hihi, limits.hihiSeverity, true  },
        { ValueAlarmLevel::LoLo, limits.lolo, limits.loloSeverity, false },
        { ValueAlarmLevel::High, limits.high, limits.highSeverity, true  },
        { ValueAlarmLevel::Low,  limits.low,  limits.lowSeverity,  false },
    };

    for(size_t i = 0; i < sizeof(levels) / sizeof(levels[0]); ++i)
    {
        const Level& l = levels[i];

        if(std::isnan(l.limit) || l.severity <= 0)
            continue;

        /* Hysteresis widens the band only for the level already active. */
        const double band = (previous == l.id) ? h : 0.0;

        const bool inAlarm = l.upper
            ? value >= l.limit - band
            : value <= l.limit + band;

        if(inAlarm)
        {
            ValueAlarmResult r;
            r.level = l.id;
            r.severity = l.severity > 3 ? 3 : l.severity;
            r.status = valueAlarmStatus(l.id);
            r.message = valueAlarmMessage(l.id);
            return r;
        }
    }

    ValueAlarmResult none;
    none.level = ValueAlarmLevel::None;
    none.severity = 0;
    none.status = 0;
    none.message = valueAlarmMessage(ValueAlarmLevel::None);
    return none;
}

/* ---------------------------------------------------------------------
 * PVRecord adapter (NTScalar valueAlarm / alarm fields)
 * ------------------------------------------------------------------- */

/** @brief The number at `path` (double or int32), or `fallback`. */
inline double alarmDouble(
    const PVRecord& record,
    const char* path,
    double fallback)
{
    const PVValue::Node* n = record.value.find(path);
    if(n == 0)
        return fallback;
    /* ai/ao limits are double; longin/longout limits are int32. */
    switch(n->kind)
    {
    case PVValue::Kind::Float64: return n->float64Value;
    case PVValue::Kind::Int32:   return n->int32Value;
    case PVValue::Kind::Int64:   return static_cast<double>(n->int64Value);
    default:                     return fallback;
    }
}

/** @brief The int32 at `path`, or `fallback`. */
inline int alarmInt(
    const PVRecord& record,
    const char* path,
    int fallback)
{
    const PVValue::Node* n = record.value.find(path);

    return n && n->kind == PVValue::Kind::Int32
        ? n->int32Value : fallback;
}

/** @brief The bool at `path` (false when missing). */
inline bool alarmBool(
    const PVRecord& record,
    const char* path)
{
    const PVValue::Node* n = record.value.find(path);

    return n && n->kind == PVValue::Kind::Bool
        && n->boolValue;
}

/** @brief Numeric scalar value as double: Float64, Int32 or Int64. */
inline bool alarmNumericValue(const PVRecord& record, double& value)
{
    const PVValue::Node* n = record.value.find("value");
    if(n == 0)
        return false;

    switch(n->kind)
    {
    case PVValue::Kind::Float64: value = n->float64Value; return true;
    case PVValue::Kind::Int32:   value = n->int32Value;   return true;
    case PVValue::Kind::Int64:   value = static_cast<double>(n->int64Value); return true;
    default:                     return false;
    }
}

/**
 * @brief The alarm limits and severities of a record's valueAlarm structure.
 */
inline ValueAlarmLimits readValueAlarmLimits(const PVRecord& record)
{
    const double nan = std::numeric_limits<double>::quiet_NaN();

    ValueAlarmLimits l;
    l.lolo = alarmDouble(record, "valueAlarm.lowAlarmLimit", nan);
    l.low  = alarmDouble(record, "valueAlarm.lowWarningLimit", nan);
    l.high = alarmDouble(record, "valueAlarm.highWarningLimit", nan);
    l.hihi = alarmDouble(record, "valueAlarm.highAlarmLimit", nan);
    l.loloSeverity = alarmInt(record, "valueAlarm.lowAlarmSeverity", 0);
    l.lowSeverity  = alarmInt(record, "valueAlarm.lowWarningSeverity", 0);
    l.highSeverity = alarmInt(record, "valueAlarm.highWarningSeverity", 0);
    l.hihiSeverity = alarmInt(record, "valueAlarm.highAlarmSeverity", 0);
    l.hysteresis   = alarmDouble(record, "valueAlarm.hysteresis", 0.0);
    return l;
}

/**
 * @brief Evaluate and store the value alarm of a numeric NTScalar record.
 *
 * Returns the new severity (0..3), 0 without touching the alarm when
 * valueAlarm.active is false, or -1 when the value is missing,
 * non-numeric or not finite (alarm left unchanged).
 */
inline int evaluateValueAlarm(PVRecord& record)
{
    if(!alarmBool(record, "valueAlarm.active"))
        return 0;

    double value = 0.0;
    if(!alarmNumericValue(record, value) || !std::isfinite(value))
        return -1;

    const PVValue::Node* oldMessageNode =
        record.value.find("alarm.message");

    const ValueAlarmLevel previous =
        oldMessageNode && oldMessageNode->kind == PVValue::Kind::String
            ? valueAlarmLevelFromMessage(oldMessageNode->stringValue)
            : ValueAlarmLevel::None;

    const ValueAlarmResult r =
        selectValueAlarm(value, readValueAlarmLimits(record), previous);

    record.value.setInt32("alarm.severity", r.severity);
    record.value.setInt32("alarm.status", r.status);
    record.value.setString("alarm.message", r.message);

    return r.severity;
}

} // namespace paras

#endif
