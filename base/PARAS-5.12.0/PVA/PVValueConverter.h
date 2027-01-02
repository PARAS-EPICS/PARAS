/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PVValueConverter.h
 * @brief PVValueConverter: copies an NTScalar into a PVValue tree.
 */
#ifndef PVVALUECONVERTER_H_
#define PVVALUECONVERTER_H_

#include "NTScalar.h"
#include "PVValue.h"

/**
 * @brief Fills a value tree (PVValue) from an NTScalar: the value and its
 *        alarm, timeStamp, display, control and valueAlarm parts.
 */
class PVValueConverter
{
public:
    static bool fromNTScalar(
        const NTScalar& source,
        PVValue& destination);
};

#endif
