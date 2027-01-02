// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVValueConverter.cpp
 * @brief Copies an NTScalar (the simple value + alarm + timeStamp form) into a
 *        record's value tree.
 */
#include "PVValueConverter.h"

/**
 * @brief Copy every part of an NTScalar (value, alarm, timeStamp, display with
 *        form, control, valueAlarm) into the value tree.
 */
bool PVValueConverter::fromNTScalar(
    const NTScalar& v,
    PVValue& value)
{
    if(!value.setFloat64(
            "value",
            v.value))
        return false;

    if(!value.setInt32(
            "alarm.severity",
            v.alarmSeverity))
        return false;

    if(!value.setInt32(
            "alarm.status",
            v.alarmStatus))
        return false;

    if(!value.setString(
            "alarm.message",
            v.alarmMessage))
        return false;

    if(!value.setInt64(
            "timeStamp.secondsPastEpoch",
            v.secondsPastEpoch))
        return false;

    if(!value.setInt32(
            "timeStamp.nanoseconds",
            v.nanoseconds))
        return false;

    if(!value.setInt32(
            "timeStamp.userTag",
            v.userTag))
        return false;

    if(!value.setFloat64(
            "display.limitLow",
            v.displayLimitLow))
        return false;

    if(!value.setFloat64(
            "display.limitHigh",
            v.displayLimitHigh))
        return false;

    if(!value.setString(
            "display.description",
            v.displayDescription))
        return false;

    if(!value.setString(
            "display.units",
            v.displayUnits))
        return false;

    if(!value.setInt32(
            "display.precision",
            v.displayPrecision))
        return false;

    if(!value.setInt32(
            "display.form.index",
            v.formIndex))
        return false;

    if(!value.setStringArray(
            "display.form.choices",
            v.formChoices))
        return false;

    if(!value.setFloat64(
            "control.limitLow",
            v.controlLimitLow))
        return false;

    if(!value.setFloat64(
            "control.limitHigh",
            v.controlLimitHigh))
        return false;

    if(!value.setFloat64(
            "control.minStep",
            v.controlMinStep))
        return false;

    if(!value.setBool(
            "valueAlarm.active",
            v.valueAlarmActive))
        return false;

    if(!value.setFloat64(
            "valueAlarm.lowAlarmLimit",
            v.lowAlarmLimit))
        return false;

    if(!value.setFloat64(
            "valueAlarm.lowWarningLimit",
            v.lowWarningLimit))
        return false;

    if(!value.setFloat64(
            "valueAlarm.highWarningLimit",
            v.highWarningLimit))
        return false;

    if(!value.setFloat64(
            "valueAlarm.highAlarmLimit",
            v.highAlarmLimit))
        return false;

    if(!value.setInt32(
            "valueAlarm.lowAlarmSeverity",
            v.lowAlarmSeverity))
        return false;

    if(!value.setInt32(
            "valueAlarm.lowWarningSeverity",
            v.lowWarningSeverity))
        return false;

    if(!value.setInt32(
            "valueAlarm.highWarningSeverity",
            v.highWarningSeverity))
        return false;

    if(!value.setInt32(
            "valueAlarm.highAlarmSeverity",
            v.highAlarmSeverity))
        return false;



    if(!value.setFloat64(
            "valueAlarm.hysteresis",
            v.hysteresis))
        return false;

    return true;
}
