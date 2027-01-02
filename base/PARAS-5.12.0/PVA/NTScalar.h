/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file NTScalar.h
 * @brief NTScalar: the plain C++ view of an epics:nt/NTScalar:1.0 value (value,
 *        alarm, timeStamp, display, control) that the PVA server fills and
 *        encodes.
 * @date Aug 19, 2026
 * @author radhika
 */

#ifndef NTSCALAR_H_
#define NTSCALAR_H_

#ifndef NTSCALAR_H
#define NTSCALAR_H

#include <stdint.h>
#include <string>
#include <vector>

/**
 * @brief The parts of an NTScalar as plain C++ fields: value, alarm, timeStamp,
 *        display (with form), control and valueAlarm.
 *
 * PVValueConverter copies it into a record's value tree.
 */
struct NTScalar
{
    double value;

    int32_t alarmSeverity;
    int32_t alarmStatus;
    std::string alarmMessage;

    int64_t secondsPastEpoch;
    int32_t nanoseconds;
    int32_t userTag;

    double displayLimitLow;
    double displayLimitHigh;
    std::string displayDescription;
    std::string displayUnits;
    int32_t displayPrecision;

    int32_t formIndex;
    std::vector<std::string> formChoices;

    double controlLimitLow;
    double controlLimitHigh;
    double controlMinStep;

    bool valueAlarmActive;

    double lowAlarmLimit;
    double lowWarningLimit;
    double highWarningLimit;
    double highAlarmLimit;

    int32_t lowAlarmSeverity;
    int32_t lowWarningSeverity;
    int32_t highWarningSeverity;
    int32_t highAlarmSeverity;

    double hysteresis;
};

#endif



#endif /* NTSCALAR_H_ */
