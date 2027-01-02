/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PVALOGC_H_
#define PVALOGC_H_

/**
 * @file PVALogC.h
 * @brief C interface to the PARAS log, for C sources (e.g. RTEMS/FreeRTOS
 *        start-up code).
 *
 * Same level filter (g_logLevel), lock and output as PVA_LOG; a newline is
 * added, so formats need no trailing "\\n".
 */

#define PARAS_LOG_ERROR 0
#define PARAS_LOG_WARN  1
#define PARAS_LOG_INFO  2
#define PARAS_LOG_DEBUG 3
#define PARAS_LOG_TRACE 4

#ifdef __cplusplus
extern "C" {
#endif

void paras_log(int level, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

#ifdef __cplusplus
}
#endif

#endif /* PVALOGC_H_ */
