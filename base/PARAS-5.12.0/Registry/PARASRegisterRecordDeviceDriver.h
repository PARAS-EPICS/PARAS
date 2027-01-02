/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PARASRegisterRecordDeviceDriver.h
 * @brief Registration of the compiled-in record and device support.
 */
#ifndef PARAS_REGISTER_RECORD_DEVICE_DRIVER_H
#define PARAS_REGISTER_RECORD_DEVICE_DRIVER_H

/**
 * @brief Publish every compiled record-support and device-support
 *        implementation.
 *
 * Call once at startup, before PARAS_loadDeviceSupportDBD(). Calling it again
 * is harmless and returns the result of the first call. Returns false if any
 * registration was rejected (a programming error, reported on stderr).
 */
bool PARAS_registerRecordDeviceDriver();

#endif
