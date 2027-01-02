// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file avginRecord.h
 * @brief Record type "avgin": an analog input that averages its last NAVG
 *        readings.
 *
 * PV structure: the ai layout (NTScalar double: value, alarm, timeStamp,
 * display, control, valueAlarm) plus
 *
 *     avg.size    int32     NAVG, the window length (from the .db, default 10)
 *     avg.n       int32     readings in the window so far
 *     avg.window  double[]  the readings, oldest first
 *     avg.last    double    the latest reading
 *     avg.min     double    smallest reading in the window
 *     avg.max     double    largest reading in the window
 *
 * value is the mean of the window. Limits (HIHI ... LOLO) apply to it as on
 * an ai. Device support for avgin fills "value" with one reading.
 */
#ifndef AVGIN_RECORD_H
#define AVGIN_RECORD_H

#include "RecordSupport.h"
#include "DBRecord.h"

/**
 * @brief A new record type is two pieces of code: createRecord() builds the PV
 *        structure clients see, and the RecordSupport methods give its
 *        behaviour when the IOC initialises and processes it.
 *
 * Device support stays separate, so the same averaging works with any source of
 * readings.
 */
class AvginRecordSupport : public RecordSupport
{
public:
    long initRecord(PVRecord& record, int pass) override;
    long process(PVRecord& record, DeviceSupport* device, void* devicePrivate) override;
    long write(PVRecord& record, DeviceSupport* device, void* devicePrivate) override;  ///< input: refused

    /**
     * @brief Builds an avgin record's PV structure (registered with the type).
     */
    static bool createRecord(const DBRecordDef& def, PVRecord& record);
};

#endif
