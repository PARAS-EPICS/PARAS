/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file devicetree.h
 * @brief TEST ONLY (zephyr_host_shim): a chosen zephyr,console only.
 */
#ifndef PARAS_ZEPHYR_HOST_SHIM_DEVICETREE_H
#define PARAS_ZEPHYR_HOST_SHIM_DEVICETREE_H
#define DT_HAS_CHOSEN(x) 1
#define DT_CHOSEN(x) x
#define DEVICE_DT_GET(x) (&zshim_console_device)
#define DT_HAS_COMPAT_STATUS_OKAY(compat) 0
#endif
