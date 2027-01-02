/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PVValueConverter.h
 * @brief PVValueConverter: copies an NTScalar into a PVValue tree.
 */
#ifndef PVVALUECONVERTER_H_
#define PVVALUECONVERTER_H_

#include "NTScalar.h"
#include "PVValue.h"

class PVValueConverter
{
public:
    static bool fromNTScalar(
        const NTScalar& source,
        PVValue& destination);
};

#endif
