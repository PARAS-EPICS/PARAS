/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DeviceSupportDBD.h
 * @brief Reads .dbd text for its device() lines: device(\<record type>, \<link
 *        type>, \<implementation>, "\<DTYP>").
 */
#ifndef PARAS_DEVICE_SUPPORT_DBD_H
#define PARAS_DEVICE_SUPPORT_DBD_H

#include <string>

/**
 * @brief Load device(...) declarations from a PARAS DBD file and turn them into
 *        DeviceSupportRegistry mappings.
 *
 * Supported syntax (V17):
 *
 *     device(recordType, CONSTANT, implementationName, "DTYP name")
 *     # comments
 *
 * The load is all-or-nothing: on any error nothing from this file stays
 * registered, a diagnostic is printed to stderr, and false is returned.
 * Call after PARAS_registerRecordDeviceDriver() and before records are
 * initialized.
 */
bool PARAS_loadDeviceSupportDBD(const std::string& filename);

/**
 * @brief Same, from DBD text in memory (a support module's built-in DBD).
 *        sourceName is used in messages only.
 */
bool PARAS_loadDeviceSupportDBDText(const std::string& text, const std::string& sourceName);

#endif
