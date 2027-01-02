// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file MbbRecordSupport.cpp
 * @brief Record support for mbbi, mbbo, mbbiDirect and mbboDirect (header for
 *        the fields). mbbi/mbbo: the raw value is masked and shifted (MASK from
 *        NOBT when not set, SHFT), then matched against ZRVL..FFVL to give the
 *        state; each state has its severity (ZRSV..FFSV), an unknown state
 *        UNSV, and a change of state COSV.
 *
 * The Direct records expose the bits B0..B1F.
 */
#include "MbbRecordSupport.h"

#include "DeviceSupport.h"
#include "PVRecord.h"
#include "RecordFields.h"
#include "AlarmStatus.h"

#include <string>

namespace paras {

namespace {

const char* const kValueFields[16] = {
    "ZRVL", "ONVL", "TWVL", "THVL", "FRVL", "FVVL", "SXVL", "SVVL",
    "EIVL", "NIVL", "TEVL", "ELVL", "TVVL", "TTVL", "FTVL", "FFVL" };
const char* const kSeverityFields[16] = {
    "ZRSV", "ONSV", "TWSV", "THSV", "FRSV", "FVSV", "SXSV", "SVSV",
    "EISV", "NISV", "TESV", "ELSV", "TVSV", "TTSV", "FTSV", "FFSV" };


/** @brief menuAlarmSevr text or number -> 0..3. */
int severityOf(const PVRecord& record, const char* field)
{
    const std::string t = fieldText(record, field, "NO_ALARM");
    if(t == "MINOR" || t == "1") return 1;
    if(t == "MAJOR" || t == "2") return 2;
    if(t == "INVALID" || t == "3") return 3;
    return 0;
}

/** @brief The state index (value.index), or -1. */
int32_t indexOf(const PVRecord& record)
{
    const PVValue::Node* n = record.value.find("value.index");
    return (n != nullptr && n->kind == PVValue::Kind::Int32) ? n->int32Value : -1;
}

/** @brief The integer value, or 0. */
int32_t intValueOf(const PVRecord& record)
{
    const PVValue::Node* n = record.value.find("value");
    return (n != nullptr && n->kind == PVValue::Kind::Int32) ? n->int32Value : 0;
}

/**
 * @brief State alarm (state severity, or UNSV for an unknown state) and change
 *        of state (COSV), as EPICS mbbi/mbbo checkAlarms().
 *
 * `last` is LALM.
 */
void setStateAlarm(PVRecord& record, int index, bool known)
{
    int severity = 0, status = 0;
    const char* message = "NO_ALARM";
    const int stateSeverity = known ? mbbStateSeverity(record, index) : severityOf(record, "UNSV");
    if(stateSeverity > 0)
    {
        severity = stateSeverity;
        status = pvaAlarmStatus("STATE");
        message = "STATE";
    }
    const int last = static_cast<int>(fieldNumber(record, "LALM", -1));
    const int cos = severityOf(record, "COSV");
    if(last >= 0 && last != index && cos > severity)
    {
        severity = cos;
        status = pvaAlarmStatus("COS");
        message = "COS";
    }
    setFieldNumber(record, "LALM", index);
    record.value.setInt32("alarm.severity", severity);
    record.value.setInt32("alarm.status", status);
    record.value.setString("alarm.message", message);
}

} // namespace

uint32_t mbbMask(const PVRecord& record)
{
    const uint32_t shft = static_cast<uint32_t>(fieldNumber(record, "SHFT", 0));
    /* MASK 0 means "not set", as in EPICS init_record: it is then computed
     * from NOBT. */
    const uint32_t mask = bitsOf(fieldNumber(record, "MASK", 0));
    if(mask != 0)
        return mask;
    const int nobt = static_cast<int>(fieldNumber(record, "NOBT", 0));
    if(nobt > 0 && nobt < 32)
        return ((1u << nobt) - 1u) << (shft & 31u);
    return 0xFFFFFFFFu;
}

/**
 * @brief True when any state value field (ZRVL..FFVL) is set, so RVAL maps to
 *        states through them.
 */
bool mbbStateValuesDefined(const PVRecord& record)
{
    for(int k = 0; k < 16; ++k)
        if(fieldNumber(record, kValueFields[k], 0) != 0)
            return true;
    return false;
}

/** @brief The raw value of state `index` (its ZRVL..FFVL field). */
uint32_t mbbStateValue(const PVRecord& record, int index)
{
    if(index < 0 || index > 15)
        return 0;
    return static_cast<uint32_t>(fieldNumber(record, kValueFields[index], 0));
}

int mbbStateSeverity(const PVRecord& record, int index)
{
    if(index < 0 || index > 15)
        return 0;
    return severityOf(record, kSeverityFields[index]);
}

/**
 * @brief Find the state whose value (ZRVL..FFVL) equals the masked raw reading;
 *        -1 if none, which gives the UNSV alarm.
 */
int mbbStateFromRaw(const PVRecord& record, uint32_t raw)
{
    for(int k = 0; k < 16; ++k)
        if(mbbStateValue(record, k) == raw)
            return k;
    return -1;
}

} // namespace paras

using namespace paras;

// ---- mbbi --------------------------------------------------------------------------

long MbbiRecordSupport::initRecord(PVRecord& record, int pass)
{
    if(pass == 0 && record.value.find("value.index") == nullptr)
        return -1;
    return 0;
}

/**
 * @brief Read RVAL, mask and shift it, find the matching state; an unknown
 *        value keeps VAL and raises the UNSV alarm.
 */
long MbbiRecordSupport::process(PVRecord& record, DeviceSupport* device, void* data)
{
    if(device == nullptr)
        return -1;
    long status = device->read(record, data);
    bool known = true;
    if(status == kDeviceReadRaw)
    {
        const uint32_t shft = static_cast<uint32_t>(fieldNumber(record, "SHFT", 0)) & 31u;
        const uint32_t raw = (bitsOf(fieldNumber(record, "RVAL", 0)) & mbbMask(record)) >> shft;
        int index;
        if(mbbStateValuesDefined(record))
        {
            index = mbbStateFromRaw(record, raw);
            known = index >= 0;
            if(!known)
                index = indexOf(record);   // keep VAL; the alarm says UNSV
        }
        else
        {
            index = static_cast<int>(raw);
            known = index <= 15;
        }
        record.value.setInt32("value.index", index);
        status = 0;
    }
    if(status != 0)
        return status;
    const int index = indexOf(record);
    setStateAlarm(record, index, known && index >= 0 && index <= 15);
    return 0;
}

// ---- mbbo --------------------------------------------------------------------------

long MbboRecordSupport::initRecord(PVRecord& record, int pass)
{
    if(pass == 0 && record.value.find("value.index") == nullptr)
        return -1;
    return 0;
}

long MbboRecordSupport::write(PVRecord& record, DeviceSupport* device, void* data)
{
    const int index = indexOf(record);
    if(index < 0 || index > 15)
        return -1;
    const uint32_t shft = static_cast<uint32_t>(fieldNumber(record, "SHFT", 0)) & 31u;
    const uint32_t value = mbbStateValuesDefined(record) ? mbbStateValue(record, index)
                                                          : static_cast<uint32_t>(index);
    setFieldNumber(record, "RVAL", static_cast<double>(value << shft));
    return device ? device->write(record, data) : -1;
}

long MbboRecordSupport::process(PVRecord& record, DeviceSupport*, void*)
{
    const int index = indexOf(record);
    setStateAlarm(record, index, index >= 0 && index <= 15);
    return 0;
}

// ---- mbbiDirect --------------------------------------------------------------------

long MbbiDirectRecordSupport::initRecord(PVRecord& record, int pass)
{
    if(pass == 0 && record.value.find("value") == nullptr)
        return -1;
    return 0;
}

long MbbiDirectRecordSupport::process(PVRecord& record, DeviceSupport* device, void* data)
{
    if(device == nullptr)
        return -1;
    long status = device->read(record, data);
    if(status == kDeviceReadRaw)
    {
        const uint32_t shft = static_cast<uint32_t>(fieldNumber(record, "SHFT", 0)) & 31u;
        const uint32_t raw = bitsOf(fieldNumber(record, "RVAL", 0)) & mbbMask(record);
        record.value.setInt32("value", static_cast<int32_t>(raw >> shft));
        status = 0;
    }
    return status;
}

// ---- mbboDirect --------------------------------------------------------------------

long MbboDirectRecordSupport::initRecord(PVRecord& record, int pass)
{
    if(pass == 0 && record.value.find("value") == nullptr)
        return -1;
    return 0;
}

long MbboDirectRecordSupport::write(PVRecord& record, DeviceSupport* device, void* data)
{
    const uint32_t shft = static_cast<uint32_t>(fieldNumber(record, "SHFT", 0)) & 31u;
    const uint32_t raw = (static_cast<uint32_t>(intValueOf(record)) << shft) & mbbMask(record);
    setFieldNumber(record, "RVAL", static_cast<double>(raw));
    return device ? device->write(record, data) : -1;
}

long MbboDirectRecordSupport::process(PVRecord&, DeviceSupport*, void*)
{
    return 0;
}
