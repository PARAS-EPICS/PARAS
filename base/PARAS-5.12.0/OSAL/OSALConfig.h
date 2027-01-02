/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file OSALConfig.h
 * @brief Operating System Abstraction Layer configuration.
 *
 * The operating system is selected at build time.
 */

#ifndef OSAL_CONFIG_H_
#define OSAL_CONFIG_H_

/** @brief Supported operating systems */
#define OSAL_OS_LINUX       1
#define OSAL_OS_FREERTOS    2
#define OSAL_OS_VXWORKS     3
#define OSAL_OS_RTEMS       4
#define OSAL_OS_UCOS3       5   /* Micrium uC/OS-III */
#define OSAL_OS_ZEPHYR      6   /* Zephyr RTOS */

/*
 * OSAL_TARGET_OS must be supplied by the build system.
 *
 * Example:
 *
 *   -DOSAL_TARGET_OS=OSAL_OS_LINUX
 *
 * If nothing is supplied, default to Linux.
 */
#ifndef OSAL_TARGET_OS
#define OSAL_TARGET_OS OSAL_OS_LINUX
#endif


/*
 * Validate target OS
 */
#if (OSAL_TARGET_OS != OSAL_OS_LINUX) && \
    (OSAL_TARGET_OS != OSAL_OS_FREERTOS) && \
    (OSAL_TARGET_OS != OSAL_OS_VXWORKS) && \
    (OSAL_TARGET_OS != OSAL_OS_RTEMS) && \
    (OSAL_TARGET_OS != OSAL_OS_UCOS3) && \
    (OSAL_TARGET_OS != OSAL_OS_ZEPHYR)

#error "Unsupported OSAL_TARGET_OS"

#endif


/*
 * Convenience compile-time flags
 */
#if OSAL_TARGET_OS == OSAL_OS_LINUX

#define OSAL_IS_LINUX       1
#define OSAL_IS_FREERTOS    0
#define OSAL_IS_VXWORKS     0
#define OSAL_IS_RTEMS       0
#define OSAL_IS_UCOS3       0
#define OSAL_IS_ZEPHYR      0

#elif OSAL_TARGET_OS == OSAL_OS_FREERTOS

#define OSAL_IS_LINUX       0
#define OSAL_IS_FREERTOS    1
#define OSAL_IS_VXWORKS     0
#define OSAL_IS_RTEMS       0
#define OSAL_IS_UCOS3       0
#define OSAL_IS_ZEPHYR      0

#elif OSAL_TARGET_OS == OSAL_OS_VXWORKS

#define OSAL_IS_LINUX       0
#define OSAL_IS_FREERTOS    0
#define OSAL_IS_VXWORKS     1
#define OSAL_IS_RTEMS       0
#define OSAL_IS_UCOS3       0
#define OSAL_IS_ZEPHYR      0

#elif OSAL_TARGET_OS == OSAL_OS_RTEMS

#define OSAL_IS_LINUX       0
#define OSAL_IS_FREERTOS    0
#define OSAL_IS_VXWORKS     0
#define OSAL_IS_RTEMS       1
#define OSAL_IS_UCOS3       0
#define OSAL_IS_ZEPHYR      0

#elif OSAL_TARGET_OS == OSAL_OS_UCOS3

#define OSAL_IS_LINUX       0
#define OSAL_IS_FREERTOS    0
#define OSAL_IS_VXWORKS     0
#define OSAL_IS_RTEMS       0
#define OSAL_IS_UCOS3       1
#define OSAL_IS_ZEPHYR      0

#elif OSAL_TARGET_OS == OSAL_OS_ZEPHYR

#define OSAL_IS_LINUX       0
#define OSAL_IS_FREERTOS    0
#define OSAL_IS_VXWORKS     0
#define OSAL_IS_RTEMS       0
#define OSAL_IS_UCOS3       0
#define OSAL_IS_ZEPHYR      1

#endif

#endif /* OSAL_CONFIG_H_ */
