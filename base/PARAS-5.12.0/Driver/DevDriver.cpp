// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevDriver.cpp
 * @brief Device support DTYP "Driver": see DevDriver.h.
 */
#include "DevDriver.h"

#include "Driver.h"

#include "PVRecord.h"
#include "RecordFields.h"
#include "OSALTime.h"
#include "../IOC/RecordTimeStamp.h"
#include "../PVA/PVALog.h"
#include "../RecordSupport/AlarmStatus.h"
#include "../RecordSupport/MbbRecordSupport.h"
#include "../RecordSupport/RecordConvert.h"
#include "../Registry/PARASRegistry.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace {

/**
 * @brief Per-record data of DTYP "Driver": the driver and parameter it is bound
 *        to, and its alarm.
 */
struct DriverRecord
{
    paras::Driver* driver = 0;
    int index = -1;
    /**
     * @brief Alarm of the last processing, and the one raised on the record.
     */
    int severity = 3;
    const char* status = "UDF";
    std::string message = "UDF: no value from the driver yet";
    const char* raised = 0;
    int raisedSeverity = 0;
};

/**
 * @brief The record's alarm message starts with the status ("WRITE: GAIN must
 *        be 1..64"), as the IOC's other alarms do: the IOC clears a device
 *        alarm only while the message still names its status, so a later good
 *        write or read takes the alarm off the record again.
 */
void setAlarm(DriverRecord& m, int severity, const char* status, const std::string& message)
{
    m.severity = severity;
    m.status = severity > 0 ? status : 0;
    if(severity <= 0)
        m.message.clear();
    else if(status == 0 || message.empty() || message.compare(0, std::strlen(status), status) == 0)
        m.message = message;
    else
        m.message = std::string(status) + ": " + message;
}

/** @brief The board and every driver, for the dbior-style report. */
std::string driverReport()
{
    return paras::hal::board().report() + paras::Driver::reportAll();
}
typedef std::string (*ReportFunction)();
ReportFunction g_report = &driverReport;

/** @brief The record's value as a number (double, integer or enum index). */
double recordNumber(const PVRecord& record)
{
    const PVValue::Node* v = record.value.find("value");
    if(v == 0)
        return 0.0;
    switch(v->kind)
    {
    case PVValue::Kind::Float64: return v->float64Value;
    case PVValue::Kind::Int32: return v->int32Value;
    case PVValue::Kind::Int64: return static_cast<double>(v->int64Value);
    default: return 0.0;
    }
}

/**
 * @brief A parameter snapshot as text (for stringin from a numeric parameter).
 */
std::string asText(const paras::Driver::Snapshot& s)
{
    char b[40];
    switch(s.type)
    {
    case paras::Driver::Int32: return std::to_string(s.i);
    case paras::Driver::Float64: std::snprintf(b, sizeof b, "%g", s.d); return b;
    case paras::Driver::String: return s.s;
    default: return std::to_string(s.array.size()) + " elements";
    }
}

} // namespace

/**
 * @brief Device support init: before the records (after 0) load the board file
 *        (PARAS_BOARD or /paras/board.hal) and add the driver report; after
 *        them, start the drivers (on their own task, so a slow driver start
 *        does not hold up iocInit).
 */
long DevDriver::init(int after)
{
    std::string error;
    if(after == 0)
    {
        static bool reportAdded = false;
        if(!reportAdded)
        {
            reportAdded = true;
            PARASRegistry::instance().add("driver-report", "driver", reinterpret_cast<void*>(&g_report));
        }
        if(!paras::loadDefaultBoard(error))
            PVA_LOG(LogLevel::ERROR, "Driver: board: %s", error.c_str());
    }
    else if(!paras::Driver::startAllDeferred())
        PVA_LOG(LogLevel::ERROR, "Driver: cannot create the driver start task");
    return 0;
}

/** @brief A new DriverRecord (bound at initRecord()). */
void* DevDriver::createPrivateData(PVRecord& record)
{
    (void)record;
    return new DriverRecord();
}

/** @brief Frees the DriverRecord. */
void DevDriver::destroyPrivateData(void* data)
{
    delete static_cast<DriverRecord*>(data);
}

/**
 * @brief Parse "@\<instance> \<PARAM>", find the driver and parameter, and
 *        check the parameter's type suits the record type.
 *
 * An output record starts from the driver's present value, so a later
 * processing does not write a stale setpoint; an input with a value from the
 * driver starts defined.
 */
long DevDriver::initRecord(PVRecord& record, void* privateData)
{
    DriverRecord& m = *static_cast<DriverRecord*>(privateData);
    const std::string& link = isOutput() ? record.deviceOutput : record.deviceInput;
    std::istringstream in(link);
    std::string name, param, extra;
    in >> name >> param >> extra;
    if(!name.empty() && name[0] == '@')
        name.erase(0, 1);
    if(name.empty() || param.empty() || !extra.empty())
    {
        PVA_LOG(LogLevel::ERROR, "Driver %s: link '%s': expected \"@<driver> <PARAM>\"", record.name.c_str(),
                link.c_str());
        return -1;
    }
    m.driver = paras::Driver::find(name);
    if(m.driver == 0)
    {
        std::string known;
        const std::vector<paras::Driver*> all = paras::Driver::all();
        for(std::size_t k = 0; k < all.size(); ++k)
            known += (k ? ", " : "") + all[k]->name();
        PVA_LOG(LogLevel::ERROR, "Driver %s: no driver '%s' (drivers: %s; a board file creates them: "
                "PARAS_BOARD or --board)", record.name.c_str(), name.c_str(), known.empty() ? "none" : known.c_str());
        return -1;
    }
    m.index = m.driver->findParam(param);
    if(m.index < 0)
    {
        PVA_LOG(LogLevel::ERROR, "Driver %s: driver '%s' has no parameter '%s'", record.name.c_str(), name.c_str(),
                param.c_str());
        return -1;
    }

    const paras::Driver::Type t = m.driver->paramType(m.index);
    const bool array = t == paras::Driver::Int32Array || t == paras::Driver::Float64Array;
    bool fits = true;
    switch(kind_)
    {
    case Waveform: case Aao: fits = array; break;
    case Stringin: fits = !array; break;
    case Stringout: fits = t == paras::Driver::String; break;
    case Ai: case Ao: case Longin: fits = t == paras::Driver::Int32 || t == paras::Driver::Float64; break;
    default: fits = t == paras::Driver::Int32; break;
    }
    if(!fits)
    {
        PVA_LOG(LogLevel::ERROR, "Driver %s: parameter %s %s cannot be used by this record type", record.name.c_str(),
                name.c_str(), param.c_str());
        return -1;
    }
    if(isOutput() && !m.driver->paramWritable(m.index))
    {
        PVA_LOG(LogLevel::ERROR, "Driver %s: parameter %s %s is read-only", record.name.c_str(), name.c_str(),
                param.c_str());
        return -1;
    }

    /* Inputs start with the driver's value where the record needs no raw
     * conversion: the driver starts later (startAllDeferred), and a value
     * set in its constructor (MODE, MAX_LENGTH ...) is shown at once. */
    paras::Driver::Snapshot s;
    if(!isOutput() && m.driver->snapshot(m.index, s) && s.defined &&
       (kind_ == Longin || kind_ == Stringin || kind_ == Bi || kind_ == Waveform ||
        (kind_ == Ai && t == paras::Driver::Float64)))
    {
        read(record, privateData);
        record.value.setInt32("alarm.severity", m.severity);
        record.value.setInt32("alarm.status", m.severity != 0 && m.status != 0 ? paras::pvaAlarmStatus(m.status) : 0);
        record.value.setString("alarm.message", m.severity != 0 ? m.message : "NO_ALARM");
    }

    /* Outputs start from the driver's value (bumpless). */
    if(isOutput() && m.driver->snapshot(m.index, s) && s.defined)
    {
        switch(kind_)
        {
        case Ao:
            if(t == paras::Driver::Float64)
                record.value.setFloat64("value", s.d);
            else
            {
                paras::setFieldNumber(record, "RVAL", s.i);
                record.value.setFloat64("value", paras::rawToEngineering(record, s.i));
            }
            break;
        case Bo: record.value.setInt32("value.index", s.i != 0); break;
        case Longout: record.value.setInt32("value", s.i); break;
        case Mbbo:
        {
            /* RVAL and the state it stands for, as EPICS mbbo init_record
             * converts a raw value read by the device: (RVAL & MASK) >> SHFT
             * matched against ZRVL..FFVL, or the number itself without them. */
            paras::setFieldNumber(record, "RVAL", s.i);
            const uint32_t shft = static_cast<uint32_t>(paras::fieldNumber(record, "SHFT", 0)) & 31u;
            const uint32_t raw = (static_cast<uint32_t>(s.i) & paras::mbbMask(record)) >> shft;
            const int index = paras::mbbStateValuesDefined(record) ? paras::mbbStateFromRaw(record, raw)
                                                                   : static_cast<int>(raw);
            if(index >= 0 && index <= 15)
                record.value.setInt32("value.index", index);
            break;
        }
        case Stringout: record.value.setString("value", s.s); break;
        case Aao:
        {
            PVValue::Node* v = record.value.find("value");
            if(v != 0 && v->kind == PVValue::Kind::DoubleArray)
            {
                std::size_t n = s.array.size();
                if(record.maxArrayElements != 0 && n > record.maxArrayElements)
                    n = record.maxArrayElements;
                v->doubleArrayValue.assign(s.array.begin(), s.array.begin() + static_cast<long>(n));
            }
            break;
        }
        default: break;
        }
        setAlarm(m, 0, 0, std::string());
        record.value.setInt32("alarm.severity", 0);
        record.value.setInt32("alarm.status", 0);
        record.value.setString("alarm.message", "NO_ALARM");
        paras::setRecordTimeStamp(record, pva::osal::TimeStamp(s.seconds, s.nanoseconds));
    }
    return 0;
}

/**
 * @brief SCAN "I/O Intr": the scan list of the record's parameter, requested
 *        when the driver publishes a change.
 *
 * @return 0, or -1 for an output record or an unbound one
 */
long DevDriver::getIoIntInfo(int cmd, PVRecord& record, void* privateData, paras::IoScanList*& list)
{
    (void)cmd;
    (void)record;
    DriverRecord& m = *static_cast<DriverRecord*>(privateData);
    if(m.driver == 0 || isOutput())
        return -1;
    list = m.driver->scanList(m.index);
    return list != 0 ? 0 : -1;
}

/**
 * @brief Copy one parameter's snapshot (value, alarm, time stamp) into the
 *        record.
 *
 * The time stamp is the driver's, i.e. when the value was measured.
 */
long DevDriver::read(PVRecord& record, void* privateData)
{
    DriverRecord& m = *static_cast<DriverRecord*>(privateData);
    paras::Driver::Snapshot s;
    if(m.driver == 0 || !m.driver->snapshot(m.index, s))
    {
        setAlarm(m, 3, "READ", "no driver");
        return 0;
    }
    if(!s.defined)
    {
        setAlarm(m, 3, "UDF", "UDF: no value from the driver yet");
        return 0;
    }
    long rc = 0;
    switch(kind_)
    {
    case Ai:
        if(s.type == paras::Driver::Float64)
            record.value.setFloat64("value", s.d);
        else
        {
            paras::setFieldNumber(record, "RVAL", s.i);
            rc = kDeviceReadRaw;
        }
        break;
    case Bi:
        paras::setFieldNumber(record, "RVAL", s.i);
        record.value.setInt32("value.index", s.i != 0);
        break;
    case Longin:
        record.value.setInt32("value", s.type == paras::Driver::Float64 ? static_cast<int32_t>(std::lround(s.d)) : s.i);
        break;
    case Mbbi:
        paras::setFieldNumber(record, "RVAL", static_cast<double>(static_cast<uint32_t>(s.i)));
        rc = kDeviceReadRaw;
        break;
    case Stringin:
    {
        std::string text = asText(s);
        if(text.size() > 39)
            text.resize(39);
        record.value.setString("value", text);
        break;
    }
    case Waveform:
    {
        PVValue::Node* v = record.value.find("value");
        if(v == 0 || v->kind != PVValue::Kind::DoubleArray)
        {
            setAlarm(m, 3, "READ", "waveform needs FTVL \"DOUBLE\" (or a numeric FTVL)");
            return 0;
        }
        std::size_t n = s.array.size();
        if(record.maxArrayElements != 0 && n > record.maxArrayElements)
            n = record.maxArrayElements;
        v->doubleArrayValue.assign(s.array.begin(), s.array.begin() + static_cast<long>(n));
        break;
    }
    default:
        break;
    }
    if(s.seconds != 0 || s.nanoseconds != 0)
        paras::setRecordTimeStamp(record, pva::osal::TimeStamp(s.seconds, s.nanoseconds));
    else
    {
        pva::osal::TimeStamp now;
        if(pva::osal::getCurrentTime(now))
            paras::setRecordTimeStamp(record, now);
    }
    setAlarm(m, s.severity, s.status != 0 ? s.status : "STATE", s.message);
    return rc;
}

/**
 * @brief A put or a processing of an output record: call the driver's write*().
 *        ao goes as float64, or as RVAL when the parameter is an integer (raw
 *        DAC counts with ESLO/EOFF conversion); a refusal gives a WRITE alarm.
 */
long DevDriver::write(PVRecord& record, void* privateData)
{
    DriverRecord& m = *static_cast<DriverRecord*>(privateData);
    if(m.driver == 0)
        return -1;
    std::string error;
    bool ok = true;
    const paras::Driver::Type t = m.driver->paramType(m.index);
    switch(kind_)
    {
    case Ao:
        ok = t == paras::Driver::Float64
           ? m.driver->writeFloat64(m.index, recordNumber(record), error)
           : m.driver->writeInt32(m.index, static_cast<int32_t>(paras::fieldNumber(record, "RVAL", 0)), error);
        break;
    case Bo:
    {
        const PVValue::Node* index = record.value.find("value.index");
        ok = m.driver->writeInt32(m.index, index != 0 && index->int32Value != 0 ? 1 : 0, error);
        break;
    }
    case Longout:
        ok = m.driver->writeInt32(m.index, static_cast<int32_t>(recordNumber(record)), error);
        break;
    case Mbbo:
        ok = m.driver->writeInt32(m.index,
                                  static_cast<int32_t>(paras::bitsOf(paras::fieldNumber(record, "RVAL", 0))),
                                  error);
        break;
    case Stringout:
    {
        const PVValue::Node* v = record.value.find("value");
        ok = m.driver->writeString(m.index, v != 0 ? v->stringValue : std::string(), error);
        break;
    }
    case Aao:
    {
        /* The whole array, at most NELM elements (the record checks that). */
        const PVValue::Node* v = record.value.find("value");
        if(v == 0 || v->kind != PVValue::Kind::DoubleArray)
        {
            ok = false;
            error = "aao needs FTVL \"DOUBLE\"";
        }
        else if(t == paras::Driver::Float64Array)
            ok = m.driver->writeFloat64Array(m.index, v->doubleArrayValue, error);
        else
        {
            std::vector<int32_t> values;
            values.reserve(v->doubleArrayValue.size());
            for(std::size_t k = 0; k < v->doubleArrayValue.size(); ++k)
            {
                const double x = std::nearbyint(v->doubleArrayValue[k]);
                values.push_back(x > 2147483647.0 ? 2147483647 : x < -2147483648.0 ? INT32_MIN
                                                                                     : static_cast<int32_t>(x));
            }
            ok = m.driver->writeInt32Array(m.index, values, error);
        }
        break;
    }
    default:
        return -1;
    }
    if(!ok)
        setAlarm(m, 2, "WRITE", error.empty() ? "rejected by the driver" : error);
    else
        setAlarm(m, 0, 0, std::string());
    m.driver->publish();
    return 0;
}

/**
 * @brief The alarm of the record's driver parameter, and the clearing of one
 *        this support raised before once the parameter is good again.
 */
int DevDriver::deviceAlarm(void* privateData, const char*& status, std::string& message) const
{
    DriverRecord& m = *static_cast<DriverRecord*>(privateData);
    if(m.severity <= 0)
    {
        status = m.raised;
        m.raised = 0;
        m.raisedSeverity = 0;
        return 0;
    }
    status = m.status;
    message = m.message;
    if(m.raised == 0 || m.severity > m.raisedSeverity)
    {
        m.raised = m.status;
        m.raisedSeverity = m.severity;
    }
    return m.severity;
}
