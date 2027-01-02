// SPDX-License-Identifier: LicenseRef-PARAS
// The ai (analog input) record. One processing:
//   1. the device support reads: either VAL directly (returns 0) or a raw
//      value into RVAL (returns kDeviceReadRaw), which is converted to VAL
//      with LINR/ESLO/EOFF (RecordConvert.h)
//   2. the limit alarms HIHI, HIGH, LOW, LOLO with HYST are applied
// A non-zero read status (no new data) leaves VAL and the alarm as they
// were. SMOO (smoothing) is not applied.
#include "AiRecordSupport.h"
#include "DeviceSupport.h"
#include "ValueAlarmSupport.h"
#include "RecordConvert.h"

#include "PVRecord.h"

#include <cstdio>
#include <cstdarg>
#include "../PVA/PVALog.h"




AiRecordSupport::AiRecordSupport()
{
}

// Two-pass init as in EPICS; the checks are done by the common code.
long AiRecordSupport::initRecord(
    PVRecord& record,
    int pass)
{
    PVA_LOG(LogLevel::DEBUG,
        "AiRecordSupport::initRecord(%s, pass=%d)",
        record.name.c_str(),
        pass);

    /*
     * EPICS record support initialization is two-pass.
     *
     * For this first PARAS implementation we only establish
     * the lifecycle. Validation and device-specific processing
     * will be added next.
     */

    return 0;
}
// Read through the device support; a raw reading left in RVAL is
// converted (RecordConvert.h), then the value alarms are checked.
long AiRecordSupport::process(PVRecord& record,
                              DeviceSupport* deviceSupport,
                              void* devicePrivate)
{
    PVA_LOG(LogLevel::DEBUG,
        "AiRecordSupport::process(%s)",
        record.name.c_str());

    if(deviceSupport == 0)
    {
        PVA_LOG(LogLevel::ERROR,
            "AiRecordSupport::process(%s): "
            "no Device Support",
            record.name.c_str());

        return -1;
    }

    long status = deviceSupport->read(record, devicePrivate);
    if(status == kDeviceReadRaw)
    {
        /* The device left a raw reading in RVAL: convert it (RecordConvert.h). */
        const double value = paras::rawToEngineering(record, paras::fieldNumber(record, "RVAL", 0.0));
        if(!record.value.setFloat64("value", value))
            return -1;
        status = 0;
    }

    if(status != 0)
        return status;

paras::evaluateValueAlarm(record);

return 0;
}

// A put to an ai: passed to the device support (Soft Channel stores it).
long AiRecordSupport::write(
    PVRecord& record,
    DeviceSupport* deviceSupport,
    void* devicePrivate)
{
    PVA_LOG(LogLevel::DEBUG,
        "AiRecordSupport::write(%s)",
        record.name.c_str());

    if(deviceSupport == 0)
    {
        PVA_LOG(LogLevel::ERROR,
            "AiRecordSupport::write(%s): "
            "no Device Support",
            record.name.c_str());

        return -1;
    }

    return deviceSupport->write(
        record,
        devicePrivate);
}
