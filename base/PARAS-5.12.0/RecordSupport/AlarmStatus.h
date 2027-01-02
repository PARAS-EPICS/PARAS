/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_ALARM_STATUS_H
#define PARAS_ALARM_STATUS_H

/**
 * @file AlarmStatus.h
 * @brief alarm.status of a record: the pvAccess alarm status (NTScalar
 *        alarm_t), not the EPICS alarm condition.
 *
 * The condition (HIHI, STATE, LINK, ...) is kept in alarm.message, where the CA
 * server reads STAT from.
 *
 *   0 NONE  1 DEVICE  2 DRIVER  3 RECORD  4 DB  5 CONF  6 UNDEFINED  7 CLIENT
 *
 * Mapping from EPICS conditions, as QSRV (EPICS 7 softIocPVA) does it:
 *   DEVICE     READ WRITE HIHI HIGH LOLO LOW STATE COS HWLIMIT
 *   DRIVER     COMM TIMEOUT UDF
 *   RECORD     CALC SCAN LINK SOFT BAD_SUB
 *   UNDEFINED  DISABLE SIMM READ_ACCESS WRITE_ACCESS (and anything else)
 */

#include <string>

namespace paras {

const int kPvaStatusNone      = 0;
const int kPvaStatusDevice    = 1;
const int kPvaStatusDriver    = 2;
const int kPvaStatusRecord    = 3;
const int kPvaStatusUndefined = 6;

/**
 * @brief An EPICS alarm condition (READ, HIHI, UDF ...) as the pvAccess
 *        alarm.status code.
 */
inline int pvaAlarmStatus(const std::string& condition)
{
    if(condition.empty() || condition == "NO_ALARM")
        return kPvaStatusNone;
    static const char* const device[] = { "READ", "WRITE", "HIHI", "HIGH", "LOLO", "LOW",
                                          "STATE", "COS", "HWLIMIT" };
    static const char* const driver[] = { "COMM", "TIMEOUT", "UDF" };
    static const char* const record[] = { "CALC", "SCAN", "LINK", "SOFT", "BAD_SUB" };
    for(std::size_t i = 0; i < sizeof device / sizeof device[0]; ++i)
        if(condition == device[i]) return kPvaStatusDevice;
    for(std::size_t i = 0; i < sizeof driver / sizeof driver[0]; ++i)
        if(condition == driver[i]) return kPvaStatusDriver;
    for(std::size_t i = 0; i < sizeof record / sizeof record[0]; ++i)
        if(condition == record[i]) return kPvaStatusRecord;
    return kPvaStatusUndefined;
}

} // namespace paras

#endif
