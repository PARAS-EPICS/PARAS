/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file NTScalarType.h
 * @brief NTScalarType: builds the pvAccess type description (introspection) of
 *        an NTScalar for a given scalar value type.
 * @date Sep 2, 2026
 * @author radhika
 */

#ifndef NTSCALARTYPE_H_
#define NTSCALARTYPE_H_

#include "TypeDef.h"

/**
 * @brief Builds the layout (TypeDef) of an NTScalar with a double value; the
 *        optional display, form, control and valueAlarm parts are included on
 *        request.
 */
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
