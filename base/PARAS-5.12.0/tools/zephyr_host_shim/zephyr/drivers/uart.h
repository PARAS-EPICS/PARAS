/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file uart.h
 * @brief TEST ONLY (zephyr_host_shim): non-blocking read of the host's stdin.
 */
#ifndef PARAS_ZEPHYR_HOST_SHIM_UART_H
#define PARAS_ZEPHYR_HOST_SHIM_UART_H
#include "../device.h"
#ifdef __cplusplus
extern "C" {
#endif
int uart_poll_in(const struct device* dev, unsigned char* c);  /* 0 got one, -1 none */
#ifdef __cplusplus
}
#endif
#endif
