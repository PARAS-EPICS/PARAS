/* SPDX-License-Identifier: LicenseRef-PARAS */
/*
 * NTScalarType.h
 *
 *  Created on: Sep 2, 2026
 *      Author: radhika
 */

#ifndef NTSCALARTYPE_H_
#define NTSCALARTYPE_H_

#include "TypeDef.h"

class NTScalarType
{
public:

    static TypeDef build(
        bool display = true,
        bool form = false,
        bool control = true,
        bool valueAlarm = true);
};

#endif
