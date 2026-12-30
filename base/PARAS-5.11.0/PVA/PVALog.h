/* SPDX-License-Identifier: LicenseRef-PARAS */
/*
 * PVALog.h
 *
 *  Created on: Sep 7, 2026
 *      Author: radhika
 */

#ifndef PVALOG_H_
#define PVALOG_H_

#include <cstdio>

#include "OSALLogMutex.h"

enum class LogLevel
{
    ERROR = 0,
    WARN  = 1,
    INFO  = 2,
    DEBUG = 3,
    TRACE = 4,
	NO_DEBUG = 5
};

extern LogLevel g_logLevel;
extern pva::osal::LogMutex g_logMutex;

#define PVA_LOG(level, ...)                                      \
    do {                                                         \
        if ((g_logLevel != LogLevel::NO_DEBUG) &&              \
            (static_cast<int>(level) <=                         \
             static_cast<int>(g_logLevel)))                    \
        {                                                        \
            pva::osal::LogGuard lock(g_logMutex); \
            std::printf(__VA_ARGS__);                           \
            std::printf("\n");                                  \
            std::fflush(stdout);                                \
        }                                                        \
    } while (0)

#endif /* PVALOG_H_ */
