// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevModbus.cpp
 * @brief "Modbus TCP" device support: records read and write Modbus TCP
 *        registers through the shared connections of ModbusClient.cpp.
 *
 * See docs/MODBUS.md for the link syntax. Records never touch the socket:
 * inputs read the latest polled data, outputs queue a write.
 */
#include "DevModbus.h"
#include "../IOC/RecordAlarm.h"

#include "ModbusClient.h"
#include "ModbusProtocol.h"
#include "PVRecord.h"
#include "RecordFields.h"
#include "../RecordSupport/RecordConvert.h"
#include "../PVA/PVALog.h"
#include "../Registry/PARASRegistry.h"
#include "OSALTask.h"
#include "OSALTime.h"
#include "paras_config.h"
#if PARAS_RECORD_MBBO || PARAS_RECORD_MBBO_DIRECT
#include "../RecordSupport/MbbRecordSupport.h"
#endif

#include <cmath>
#include <memory>
#include <sstream>

using namespace paras::modbus;

namespace {

/**
 * @brief Per-record data of a Modbus record: its parsed link, connection, the
 *        poll block it reads from (inputs and output readbacks), the result of
 *        its last write and its alarm.
 */
struct ModbusRecord
{
    std::string name;
    Link link;
    Connection* connection;
    PollBlock* block;                       ///< inputs, and the readback of outputs
    std::shared_ptr<WriteResult> write;     ///< outputs
    /** @brief Alarm of the last processing (deviceAlarm). */
    int severity;
    const char* status;
    std::string message;
    const char* raised;     ///< condition of the device alarm on the record
    int raisedSeverity = 0;
    /** @brief No connection yet; a fresh write result. */
    ModbusRecord() : connection(0), block(0), write(std::make_shared<WriteResult>()),
                     severity(0), status(0), raised(0) {}
};

void setAlarm(ModbusRecord& m, int severity, const char* status, const std::string& detail)
{
    m.severity = severity;
    m.status = status;
    if(status == 0)
        m.message.clear();
    else
        m.message = detail.empty() ? std::string(status) : std::string(status) + ": " + detail;
}

/**
 * @brief Maps a connection or transfer status to an EPICS alarm, always
 *        INVALID: no data yet -> UDF, a Modbus exception response -> READ or
 *        WRITE, no answer in time -> TIMEOUT, anything else (no connection) ->
 *        COMM.
 */
void alarmFromStatus(ModbusRecord& m, const Status& s, bool output)
{
    switch(s.kind)
    {
    case Status::Valid: setAlarm(m, 0, 0, std::string()); break;
    case Status::Pending: setAlarm(m, 3, "UDF", "no data from the device yet"); break;
    case Status::ModbusException: setAlarm(m, 3, output ? "WRITE" : "READ", s.detail); break;
    case Status::Timeout: setAlarm(m, 3, "TIMEOUT", s.detail); break;
    default: setAlarm(m, 3, "COMM", s.detail); break;
    }
}

/** @brief Driver report for the shell's dbior. */
std::string modbusReport()
{
    std::ostringstream o;
    const std::vector<ConnectionStats> all = Connection::allStats();
    if(all.empty())
        o << "  no Modbus TCP connections (no record uses DTYP \"Modbus TCP\")\n";
    for(std::size_t i = 0; i < all.size(); ++i)
    {
        const ConnectionStats& s = all[i];
        o << "  " << s.address << "  " << (s.connected ? "connected" : "NOT connected")
          << "  blocks " << s.blocks << "  requests " << s.requests << "  responses " << s.responses
          << "  exceptions " << s.exceptions << "  timeouts " << s.timeouts << "  writes " << s.writes
          << "  connects " << s.reconnects;
        if(!s.connected && !s.lastError.empty())
            o << "  (" << s.lastError << ")";
        o << "\n";
    }
    return o.str();
}

typedef std::string (*ReportFunction)();
ReportFunction g_report = &modbusReport;

/** @brief VAL of an ao (Float64) or longout (Int32). */
double numericValue(const PVRecord& record)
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
 * @brief Registers a value of the link's data type occupies (at least one).
 */
uint16_t registerCount(const Link& l)
{
    return static_cast<uint16_t>(registersFor(l.type) ? registersFor(l.type) : 1);
}

} // namespace

/**
 * @brief True for the output record types (ao, bo, longout, mbbo, mbboDirect).
 */
bool DevModbus::isOutput() const
{
    return kind_ == Ao || kind_ == Bo || kind_ == Longout || kind_ == Mbbo || kind_ == MbboDirect;
}

bool DevModbus::acceptsInputLink() const { return !isOutput(); }
/** @brief Output records take an OUT link. */
bool DevModbus::acceptsOutputLink() const { return isOutput(); }

long DevModbus::init(int after)
{
    if(after == 0)
        PARASRegistry::instance().add("driver-report", "Modbus TCP", reinterpret_cast<void*>(&g_report));
    return 0;
}

void* DevModbus::createPrivateData(PVRecord& record)
{
    ModbusRecord* m = new ModbusRecord();
    m->name = record.name;
    return m;
}

/**
 * @brief Frees the record's data; the connection and poll blocks stay (shared
 *        and never freed).
 */
void DevModbus::destroyPrivateData(void* data)
{
    /* The connection task may still hold the shared write result and the
     * poll block; both outlive the record (blocks are never freed). */
    delete static_cast<ModbusRecord*>(data);
}

/**
 * @brief Parse the link, check it fits the record type (bit tables for bi/bo,
 *        float types for ai/ao ...), register the poll block.
 *
 * Outputs read the device once at start (bounded; quick when the device is
 * down) so they start from its value.
 */
long DevModbus::initRecord(PVRecord& record, void* privateData)
{
    ModbusRecord& m = *static_cast<ModbusRecord*>(privateData);
    const std::string& text = isOutput() ? record.deviceOutput : record.deviceInput;
    std::string error;
    if(!parseLink(text, isOutput(), m.link, error))
    {
        PVA_LOG(LogLevel::ERROR, "Modbus TCP %s: %s '%s': %s", record.name.c_str(),
                isOutput() ? "OUT" : "INP", text.c_str(), error.c_str());
        return -1;
    }
    const bool bitRecord = kind_ == Bi || kind_ == Bo;
    if(!bitRecord && isBitTable(m.link.table))
    {
        PVA_LOG(LogLevel::ERROR, "Modbus TCP %s: table %s holds bits; use a bi or bo record",
                record.name.c_str(), tableName(m.link.table));
        return -1;
    }
    if(m.link.bit >= 0 && !(bitRecord || kind_ == Longin))
    {
        PVA_LOG(LogLevel::ERROR, "Modbus TCP %s: bit= is for bi, bo and longin records", record.name.c_str());
        return -1;
    }
    if(isFloatType(m.link.type) && !(kind_ == Ai || kind_ == Ao))
    {
        PVA_LOG(LogLevel::ERROR, "Modbus TCP %s: type %s needs an ai or ao record",
                record.name.c_str(), typeName(m.link.type));
        return -1;
    }
    m.connection = Connection::get(m.link.host, m.link.port);
    /* Outputs: one read at start (poll period -1 = once, and again after
     * each write) so the record starts from the device's value. */
    m.block = m.connection->addPoll(m.link.unit, m.link.table, m.link.address, registerCount(m.link),
                                    isOutput() ? -1 : m.link.pollMs, m.link.timeoutMs);
    PVA_LOG(LogLevel::INFO, "Modbus TCP %s: %s", record.name.c_str(), describeLink(m.link).c_str());

    if(!isOutput())
    {
        alarmFromStatus(m, Status(), false);
        return 0;
    }
    /* Initial readback (bounded; skipped quickly when the device is down). */
    const Status s = m.connection->waitFirstRead(m.block, m.link.timeoutMs + 1000);
    if(s.kind != Status::Valid)
    {
        PVA_LOG(LogLevel::WARN, "Modbus TCP %s: no initial readback (%s); the record keeps its VAL",
                record.name.c_str(), s.detail.c_str());
        return 0;
    }
    std::vector<uint16_t> regs;
    std::vector<bool> bits;
    m.connection->snapshot(m.block, regs, bits);
    const double value = isBitTable(m.link.table) ? (bits.empty() ? 0.0 : bits[0] ? 1.0 : 0.0)
                       : m.link.bit >= 0 ? static_cast<double>((regs[0] >> m.link.bit) & 1u)
                       : decodeNumber(regs.data(), m.link.type, m.link.order);
    switch(kind_)
    {
    case Ao:
        if(isFloatType(m.link.type))
            record.value.setFloat64("value", value);
        else
        {
            paras::setFieldNumber(record, "RVAL", value);
            record.value.setFloat64("value", paras::rawToEngineering(record, value));
        }
        break;
    case Longout:
        record.value.setInt32("value", static_cast<int32_t>(value));
        break;
    case Bo:
        record.value.setInt32("value.index", value != 0.0 ? 1 : 0);
        break;
#if PARAS_RECORD_MBBO || PARAS_RECORD_MBBO_DIRECT
    case Mbbo:
    case MbboDirect:
    {
        /* The record writes from its state (mbbo) or value (mbboDirect) at
         * every processing: set those from the device, not only RVAL. */
        const uint32_t shft = static_cast<uint32_t>(paras::fieldNumber(record, "SHFT", 0)) & 31u;
        const uint32_t raw = paras::bitsOf(value) & paras::mbbMask(record);
        paras::setFieldNumber(record, "RVAL", static_cast<double>(raw));
        if(kind_ == MbboDirect)
            record.value.setInt32("value", static_cast<int32_t>(raw >> shft));
        else
        {
            const int index = paras::mbbStateValuesDefined(record)
                ? paras::mbbStateFromRaw(record, raw >> shft) : static_cast<int>(raw >> shft);
            if(index >= 0 && index <= 15)
                record.value.setInt32("value.index", index);
            else
                PVA_LOG(LogLevel::WARN, "Modbus TCP %s: device value %u is no state of the record; "
                        "keeping VAL", record.name.c_str(), static_cast<unsigned>(raw >> shft));
        }
        break;
    }
#endif
    default:
        break;
    }
    /* Read from the device: the record starts defined (UDF 0, NO_ALARM), as
     * asyn's output readback and StreamDevice's @init do in EPICS. */
    paras::clearUndefinedAlarm(record);
    return 0;
}

long DevModbus::getIoIntInfo(int cmd, PVRecord&, void* privateData, paras::IoScanList*& list)
{
    (void)cmd;
    ModbusRecord& m = *static_cast<ModbusRecord*>(privateData);
    if(isOutput() || m.block == 0)
        return -1;
    list = &m.block->scanList;
    return 0;
}

/**
 * @brief From the latest poll: bits and integers as RVAL (converted by the
 *        record), floats as VAL.
 *
 * On an error the value stays and the alarm says why.
 */
long DevModbus::read(PVRecord& record, void* privateData)
{
    ModbusRecord& m = *static_cast<ModbusRecord*>(privateData);
    std::vector<uint16_t> regs;
    std::vector<bool> bits;
    const Status s = m.connection->snapshot(m.block, regs, bits);
    alarmFromStatus(m, s, false);
    if(s.kind != Status::Valid)
        return 0;    // value unchanged; the alarm says why
    if(kind_ == Bi)
    {
        const bool on = isBitTable(m.link.table) ? (!bits.empty() && bits[0])
                      : m.link.bit >= 0 ? ((regs[0] >> m.link.bit) & 1u) != 0
                      : decodeInteger(regs.data(), m.link.type, m.link.order) != 0;
        record.value.setInt32("value.index", on ? 1 : 0);
        return 0;
    }
    if(kind_ == Longin)
    {
        int64_t v = m.link.bit >= 0 ? ((regs[0] >> m.link.bit) & 1u)
                  : decodeInteger(regs.data(), m.link.type, m.link.order);
        if(v > 2147483647LL || v < -2147483648LL)
        {
            setAlarm(m, 2, "HWLIMIT", "value " + std::to_string(v) + " does not fit a longin");
            v = v > 0 ? 2147483647LL : -2147483648LL;
        }
        record.value.setInt32("value", static_cast<int32_t>(v));
        return 0;
    }
    if(kind_ == Ai && isFloatType(m.link.type))
    {
        record.value.setFloat64("value", decodeNumber(regs.data(), m.link.type, m.link.order));
        return 0;
    }
    /* ai (integer types), mbbi, mbbiDirect: raw value, converted by the record. */
    paras::setFieldNumber(record, "RVAL", decodeNumber(regs.data(), m.link.type, m.link.order));
    return kDeviceReadRaw;
}

/**
 * @brief Encode and queue the write, then wait for the device's answer
 *        (bounded) so the alarm describes this write.
 */
long DevModbus::write(PVRecord& record, void* privateData)
{
    ModbusRecord& m = *static_cast<ModbusRecord*>(privateData);
    std::vector<uint16_t> regs(registerCount(m.link), 0);
    uint16_t mask = 0;
    bool coil = false;
    double value = 0.0;
    switch(kind_)
    {
    case Ao:
        value = isFloatType(m.link.type) ? numericValue(record) : paras::fieldNumber(record, "RVAL", 0.0);
        break;
    case Longout:
        value = numericValue(record);
        break;
    case Bo:
    {
        const PVValue::Node* index = record.value.find("value.index");
        value = index != 0 && index->int32Value != 0 ? 1.0 : 0.0;
        break;
    }
    default:   // mbbo, mbboDirect: RVAL set by the record (state value << SHFT)
        value = paras::fieldNumber(record, "RVAL", 0.0);
        break;
    }
    if(isBitTable(m.link.table))
    {
        coil = true;
        regs[0] = value != 0.0 ? 1 : 0;
    }
    else if(m.link.bit >= 0)
    {
        mask = static_cast<uint16_t>(1u << m.link.bit);
        regs[0] = value != 0.0 ? mask : 0;
    }
    else if(!encodeNumber(value, m.link.type, m.link.order, regs.data()))
    {
        std::ostringstream detail;
        detail << "value " << value << " does not fit " << typeName(m.link.type);
        setAlarm(m, 3, "HWLIMIT", detail.str());
        return 0;    // processed; nothing written; the alarm says why
    }
    const uint64_t before = m.write->completed;
    if(!m.connection->queueWrite(m.link.unit, m.link.table, m.link.address, regs, coil, mask,
                                 m.link.timeoutMs, m.write))
    {
        alarmFromStatus(m, m.write->status, true);
        return 0;
    }
    /* Wait for the device's answer, so the alarm describes this write. The
     * connection task completes every queued write (answer, exception or
     * lost connection); the bound only guards against a stalled task. */
    const uint64_t end = pva::osal::monotonicMilliseconds() + static_cast<uint64_t>(2 * m.link.timeoutMs + 1000);
    Status s;
    for(;;)
    {
        if(m.connection->writeStatus(*m.write, before, s))
            break;
        if(pva::osal::monotonicMilliseconds() >= end)
        {
            s.kind = Status::Timeout;
            s.detail = "write not completed";
            break;
        }
        pva::osal::sleepMilliseconds(1);
    }
    alarmFromStatus(m, s, true);
    return 0;
}

/**
 * @brief The alarm of the last read or write (UDF, READ, WRITE, TIMEOUT, COMM,
 *        all INVALID), and clearing it once the device answers again.
 */
int DevModbus::deviceAlarm(void* privateData, const char*& status, std::string& message) const
{
    ModbusRecord& m = *static_cast<ModbusRecord*>(privateData);
    if(m.severity <= 0)
    {
        /* Ask the IOC to clear the alarm raised before (if any). */
        status = m.raised;
        m.raised = 0;
        m.raisedSeverity = 0;
        return 0;
    }
    status = m.status;
    message = m.message;
    /* The IOC keeps the alarm already on the record unless the new one is
     * more severe (maximize severity), so only then is the new one ours to clear. */
    if(m.raised == 0 || m.severity > m.raisedSeverity)
    {
        m.raised = m.status;
        m.raisedSeverity = m.severity;
    }
    return m.severity;
}
