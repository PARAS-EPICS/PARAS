// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file IrqInRecordSupport.cpp
 * @brief Record type "irqin" (tutorial): an analog input that is updated by an
 *        interrupt and keeps interrupt statistics.
 *
 * Implements IrqInRecordSupport.h.
 */
#include "IrqInRecordSupport.h"

#include "DeviceSupport.h"
#include "PVRecord.h"
#include "PVRecordFactory.h"
#include "ValueAlarmSupport.h"
#include "PVALog.h"

#include <cstdio>
#include <string>

namespace
{

/** @brief The int64 at `path`, or 0. */
int64_t int64Field(const PVRecord& record, const char* path)
{
    const PVValue::Node* node = record.value.find(path);
    return node && node->kind == PVValue::Kind::Int64 ? node->int64Value : 0;
}

/** @brief timeStamp as nanoseconds since the epoch. */
int64_t timeStampNs(const PVRecord& record)
{
    const PVValue::Node* nanos = record.value.find("timeStamp.nanoseconds");
    return int64Field(record, "timeStamp.secondsPastEpoch") * 1000000000LL +
           (nanos && nanos->kind == PVValue::Kind::Int32 ? nanos->int32Value : 0);
}

const char* const MISSED_PREFIX = "missed ";

/**
 * @brief The extra irq structure, added to the ai layout before it is fixed.
 */
void addIrqFields(TypeDef& type, TypeDef::Field* root)
{
    TypeDef::Field* irq = type.addStruct(root, "irq", "");
    type.addField(irq, PVATypeCode::Int64, "count");
    type.addField(irq, PVATypeCode::Int64, "missed");
    type.addField(irq, PVATypeCode::Float64, "rate");
}

} // namespace

bool IrqInRecordSupport::createRecord(const DBRecordDef& def, PVRecord& record)
{
    /* Standard ai layout plus the irq structure. Fields must be added before
     * the layout is finalised, so they go in through the extension hook. */
    if(!PVRecordFactory::createAnalogScalar(def, record, &addIrqFields))
        return false;

    record.value.setInt64("irq.count", 0);
    record.value.setInt64("irq.missed", 0);
    record.value.setFloat64("irq.rate", 0.0);
    return true;
}

long IrqInRecordSupport::initRecord(PVRecord& record, int pass)
{
    if(pass != 0)
        return 0;
    const PVValue::Node* count = record.value.find("irq.count");
    if(count == 0 || count->kind != PVValue::Kind::Int64)
    {
        PVA_LOG(LogLevel::ERROR, "%s: irqin record without irq.count", record.name.c_str());
        return -1;
    }
    return 0;
}

/**
 * @brief The record support's own work, beyond an ai: every interrupt carries a
 *        sequence number (irq.count).
 *
 * If it jumps by more than one, interrupts happened that this record never
 * processed: they are counted as missed and raise a MINOR alarm, unless a limit
 * alarm is already more important. The rate is computed from the time stamps of
 * two successive interrupts.
 */
long IrqInRecordSupport::process(PVRecord& record, DeviceSupport* deviceSupport,
                                 void* devicePrivate)
{
    if(deviceSupport == 0)
        return -1;

    /* 1. Remember the previous interrupt, then let the device update the record. */
    const int64_t previousCount = int64Field(record, "irq.count");
    const int64_t previousNs = timeStampNs(record);

    const long status = deviceSupport->read(record, devicePrivate);
    if(status != 0)
        return status;

    const int64_t count = int64Field(record, "irq.count");
    const int64_t nowNs = timeStampNs(record);

    /* 2. Interrupt statistics. count restarting below the previous value
     *    means the module was reloaded: start counting again. */
    int64_t missedNow = 0;
    if(previousCount > 0 && count > previousCount)
    {
        missedNow = count - previousCount - 1;
        if(nowNs > previousNs)
            record.value.setFloat64("irq.rate",
                1.0e9 * static_cast<double>(count - previousCount) /
                static_cast<double>(nowNs - previousNs));
    }
    if(missedNow > 0)
        record.value.setInt64("irq.missed", int64Field(record, "irq.missed") + missedNow);

    /* 3. Alarms: limit alarms first (as for ai), then missed interrupts. */
    paras::evaluateValueAlarm(record);

    /* evaluateValueAlarm() leaves the alarm untouched when no limits are
     * configured, so an alarm still set may be our own from the last update. */
    const PVValue::Node* severity = record.value.find("alarm.severity");
    const PVValue::Node* message = record.value.find("alarm.message");
    const bool ownAlarm = message && message->kind == PVValue::Kind::String &&
                          message->stringValue.compare(0, 7, MISSED_PREFIX) == 0;
    const bool limitAlarm = severity && severity->int32Value != 0 && !ownAlarm;
    if(missedNow > 0 && !limitAlarm)
    {
        record.value.setInt32("alarm.severity", 1);     // MINOR
        record.value.setInt32("alarm.status", 1);       // device
        char text[64];
        std::snprintf(text, sizeof(text), "%s%lld interrupt(s)",
                      MISSED_PREFIX, static_cast<long long>(missedNow));
        record.value.setString("alarm.message", text);
    }
    else if(missedNow == 0 && ownAlarm)
    {
        /* Clear our own alarm once interrupts arrive in sequence again. */
        record.value.setInt32("alarm.severity", 0);
        record.value.setInt32("alarm.status", 0);
        record.value.setString("alarm.message", "NO_ALARM");
    }
    return 0;
}

long IrqInRecordSupport::write(PVRecord& record, DeviceSupport* deviceSupport,
                               void* devicePrivate)
{
    (void)record;
    (void)deviceSupport;
    (void)devicePrivate;
    return -1;
}
