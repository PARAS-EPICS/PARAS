/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file device.h
 * @brief TEST ONLY (zephyr_host_shim): the console "device" is the host's
 *        stdin.
 */
#ifndef PARAS_ZEPHYR_HOST_SHIM_DEVICE_H
#define PARAS_ZEPHYR_HOST_SHIM_DEVICE_H
#include <stdbool.h>
/** @brief A device (only its name in the shim). */
struct device { const char* name; };
#ifdef __cplusplus
extern "C" const struct device zshim_console_device;
#else
extern const struct device zshim_console_device;
#endif
/** @brief True for a non-null device. */
static inline bool device_is_ready(const struct device* d) { return d != 0; }
#endif
