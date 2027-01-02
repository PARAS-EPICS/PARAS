/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_RECORD_CONVERT_H
#define PARAS_RECORD_CONVERT_H

/**
 * @file RecordConvert.h
 * @brief Raw <-> engineering-unit conversion of ai and ao records, as EPICS
 *        aiRecord / aoRecord do it (fields read from PVRecord::fields):
 *
 *   ai:  VAL  = ((RVAL + ROFF) * ASLO + AOFF) * ESLO + EOFF
 *   ao:  RVAL = round(((OVAL - EOFF) / ESLO - AOFF) / ASLO) - ROFF
 *
 * The ESLO/EOFF step applies when LINR is SLOPE or LINEAR (it is skipped for
 * NO CONVERSION). ASLO defaults to 1, ESLO to 1, the offsets to 0.
 * In EPICS, LINEAR recomputes ESLO/EOFF from EGUF/EGUL when the device
 * support reports its raw range (special_linconv); PARAS device supports do
 * not, so LINEAR uses ESLO/EOFF as given, like SLOPE. Breakpoint tables are
 * not supported (treated as NO CONVERSION).
 *
 * Also the DRVL/DRVH clamp of ao and longout outputs.
 */

#include "RecordFields.h"

#include <cmath>
#include <cstdlib>
#include <stdint.h>
#include <string>

namespace paras {

/**
 * @brief The LINR menu: no conversion, slope (ESLO/EOFF) or linear (EGUF/EGUL).
 */
enum Linr { LINR_NO_CONVERSION = 0, LINR_SLOPE = 1, LINR_LINEAR = 2 };

/**
 * @brief menuConvert: "NO CONVERSION" (0), "SLOPE" (1), "LINEAR" (2), or the
 *        index.
 */
inline Linr linrOf(const PVRecord& record)
{
    const std::string t = fieldText(record, "LINR", "NO CONVERSION");
    if(t == "SLOPE" || t == "1")
        return LINR_SLOPE;
    if(t == "LINEAR" || t == "2")
        return LINR_LINEAR;
    return LINR_NO_CONVERSION;
}

/**
 * @brief Example: a 16-bit ADC reading 0..65535 for 0..10 V: LINR "SLOPE", ESLO
 *        = 10/65535, EOFF = 0 gives VAL in volts.
 *
 * ROFF/ASLO/AOFF are the "adjustment" step (e.g. a calibration) applied before
 * ESLO/EOFF.
 */
inline double rawToEngineering(const PVRecord& record, double rval)
{
    double v = (rval + fieldNumber(record, "ROFF", 0.0)) * fieldNumber(record, "ASLO", 1.0)
             + fieldNumber(record, "AOFF", 0.0);
    if(linrOf(record) != LINR_NO_CONVERSION)
        v = v * fieldNumber(record, "ESLO", 1.0) + fieldNumber(record, "EOFF", 0.0);
    return v;
}

/**
 * @brief The inverse for outputs, rounded to the nearest integer and limited to
 *        the int32 range.
 */
inline int32_t engineeringToRaw(const PVRecord& record, double oval)
{
    double v = oval;
    if(linrOf(record) != LINR_NO_CONVERSION)
    {
        const double eslo = fieldNumber(record, "ESLO", 1.0);
        v = (eslo == 0.0) ? 0.0 : (v - fieldNumber(record, "EOFF", 0.0)) / eslo;
    }
    v -= fieldNumber(record, "AOFF", 0.0);
    const double aslo = fieldNumber(record, "ASLO", 1.0);
    if(aslo != 0.0)
        v /= aslo;
    v = (v >= 0.0) ? v + 0.5 : v - 0.5;
    if(!std::isfinite(v))
        v = 0.0;
    if(v > 2147483647.0) v = 2147483647.0;
    if(v < -2147483648.0) v = -2147483648.0;
    return static_cast<int32_t>(v) - static_cast<int32_t>(fieldNumber(record, "ROFF", 0.0));
}

/**
 * @brief EPICS ao/longout: when DRVH > DRVL, the output is clamped to [DRVL,
 *        DRVH].
 */
inline double clampDrive(const PVRecord& record, double value)
{
    if(!hasField(record, "DRVH") || !hasField(record, "DRVL"))
        return value;
    const double h = fieldNumber(record, "DRVH", 0.0), l = fieldNumber(record, "DRVL", 0.0);
    if(h <= l)
        return value;
    return value > h ? h : (value < l ? l : value);
}

} // namespace paras

#endif
