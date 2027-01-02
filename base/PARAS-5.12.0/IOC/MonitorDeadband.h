/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_MONITOR_DEADBAND_H
#define PARAS_MONITOR_DEADBAND_H

/**
 * @file MonitorDeadband.h
 * @brief Which monitor events a record processing raises, with EPICS semantics.
 *
 * EPICS record support does not post every processing to monitors. It
 * compares the new state with what it last posted and raises event bits:
 *
 *   DBE_VALUE   value moved by more than MDEL since the last value post
 *               (recGblCheckDeadband against MLST)
 *   DBE_LOG     value moved by more than ADEL since the last log post
 *               (against ALST; DBE_ARCHIVE in EPICS)
 *   DBE_ALARM   alarm status (STAT) or severity (SEVR) changed
 *               (recGblResetAlarms)
 *
 * MDEL/ADEL 0 (the default) means "on any change"; a negative value means
 * "on every processing". Records without a numeric scalar value follow
 * their EPICS record types: an enum (bi, bo) posts VALUE|LOG when its state
 * changes, a string when its text changes, arrays and structures on every
 * processing (waveform MPST/APST default "Always").
 *
 * The mask is what monitor subscribers filter on: camonitor's default mask
 * (VALUE|ALARM) sees nothing from a record whose value and alarm did not
 * change, exactly as with an EPICS IOC.
 *
 * Pure functions over PVValue: no locking, no OS calls. PARASIOC calls them
 * under the record lock.
 */

#include "PVValue.h"

#include <cmath>
#include <stdint.h>
#include <string>

namespace paras {

const uint16_t DBE_VALUE    = 1;
const uint16_t DBE_LOG      = 2;   ///< DBE_ARCHIVE
const uint16_t DBE_ALARM    = 4;
const uint16_t DBE_PROPERTY = 8;

/**
 * @brief Last posted state of one record (MLST, ALST, last STAT/SEVR, ...).
 */
struct MonitorState
{
    bool        initialized;
    double      mlst;       ///< value at the last DBE_VALUE post
    double      alst;       ///< value at the last DBE_LOG post
    std::string lastText;   ///< string records
    int32_t     lastSeverity;
    std::string lastAlarm;  ///< alarm.message, which carries STAT ("UDF", "HIHI", ...)

    /** @brief Nothing posted yet: the first update always goes out. */
    MonitorState()
        : initialized(false), mlst(0.0), alst(0.0), lastText(),
          lastSeverity(0), lastAlarm()
    {
    }
};

/**
 * @brief recGblCheckDeadband (EPICS 7): post when the value moved by more than
 *        `deadband`; a change between finite and NaN/infinite always counts.
 *
 * On a post, `last` becomes `now`.
 */
inline bool checkDeadband(double& last, double now, double deadband)
{
    double delta = 0.0;
    if(std::isfinite(now) && std::isfinite(last))
    {
        delta = std::fabs(last - now);
    }
    else if(std::isnan(now) != std::isnan(last) || std::isinf(now) != std::isinf(last))
    {
        delta = HUGE_VAL;
    }
    else if(std::isinf(now) && now != last)
    {
        delta = HUGE_VAL;   // +inf <-> -inf
    }
    if(delta > deadband)
    {
        last = now;
        return true;
    }
    return false;
}

namespace detail {

/** @brief What kind of value a monitor compares (see shapeOf()). */
enum ValueShape { SHAPE_NUMBER, SHAPE_ENUM, SHAPE_TEXT, SHAPE_ALWAYS };

/**
 * @brief What the deadband can compare: a number (MDEL/ADEL apply), a text (any
 *        change), or other shapes (arrays, unions: always post).
 */
inline ValueShape shapeOf(const PVValue& v, double& number, std::string& text)
{
    const PVValue::Node* n = v.find("value");
    if(n == 0)
        return SHAPE_ALWAYS;
    switch(n->kind)
    {
    case PVValue::Kind::Float64: number = n->float64Value; return SHAPE_NUMBER;
    case PVValue::Kind::Int32:   number = n->int32Value;   return SHAPE_NUMBER;
    case PVValue::Kind::Int64:   number = static_cast<double>(n->int64Value); return SHAPE_NUMBER;
    case PVValue::Kind::String:  text = n->stringValue;    return SHAPE_TEXT;
    case PVValue::Kind::Structure:
    {
        const PVValue::Node* index = v.find("value.index");
        if(index != 0 && index->kind == PVValue::Kind::Int32)
        {
            number = index->int32Value;
            return SHAPE_ENUM;
        }
        return SHAPE_ALWAYS;
    }
    default:
        return SHAPE_ALWAYS;   // arrays, unions, ...
    }
}

/**
 * @brief The alarm severity and message of a value (0 and "" when missing).
 */
inline void alarmOf(const PVValue& v, int32_t& severity, std::string& alarm)
{
    const PVValue::Node* s = v.find("alarm.severity");
    const PVValue::Node* m = v.find("alarm.message");
    severity = (s != 0 && s->kind == PVValue::Kind::Int32) ? s->int32Value : 0;
    alarm = (m != 0 && m->kind == PVValue::Kind::String) ? m->stringValue : std::string();
}

} // namespace detail

/**
 * @brief Take the record's current state as "already posted" (EPICS init_record
 *        sets MLST = ALST = VAL).
 *
 * Call once, before the record's first processing.
 */
inline void initMonitorState(MonitorState& state, const PVValue& value)
{
    double number = 0.0;
    std::string text;
    detail::shapeOf(value, number, text);
    state.mlst = state.alst = number;
    state.lastText = text;
    detail::alarmOf(value, state.lastSeverity, state.lastAlarm);
    state.initialized = true;
}

/**
 * @brief Events raised by processing that produced `value`, updating `state`.
 */
inline uint16_t updateMonitorState(MonitorState& state, const PVValue& value,
                                   double mdel, double adel)
{
    if(!state.initialized)
        initMonitorState(state, value);

    uint16_t mask = 0;

    int32_t severity;
    std::string alarm;
    detail::alarmOf(value, severity, alarm);
    if(severity != state.lastSeverity || alarm != state.lastAlarm)
    {
        state.lastSeverity = severity;
        state.lastAlarm = alarm;
        mask |= DBE_ALARM;
    }

    double number = 0.0;
    std::string text;
    switch(detail::shapeOf(value, number, text))
    {
    case detail::SHAPE_NUMBER:
        if(checkDeadband(state.mlst, number, mdel)) mask |= DBE_VALUE;
        if(checkDeadband(state.alst, number, adel)) mask |= DBE_LOG;
        break;
    case detail::SHAPE_ENUM:
        if(number != state.mlst)
        {
            state.mlst = state.alst = number;
            mask |= DBE_VALUE | DBE_LOG;
        }
        break;
    case detail::SHAPE_TEXT:
        if(text != state.lastText)
        {
            state.lastText = text;
            mask |= DBE_VALUE | DBE_LOG;
        }
        break;
    case detail::SHAPE_ALWAYS:
        mask |= DBE_VALUE | DBE_LOG;
        break;
    }
    return mask;
}

} // namespace paras

#endif
