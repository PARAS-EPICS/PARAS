// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevStream.cpp
 * @brief "stream" device support: records run StreamDevice protocols on a port.
 *
 * See DevStream.h for the link and behaviour, docs/STREAM.md for the guide.
 *
 *   initRecord   parse the link, build the protocol, find the port, run \@init
 *   read/write   own the port, run the protocol, store what an "in" read
 *   getIoIntInfo I/O Intr: the port's listener hands matching unsolicited
 *                messages to the record, which then processes
 *   deviceAlarm  the alarm of the last run, for the IOC
 *
 * Per record state is a StreamRecord (the device private data).
 */
#include "DevStream.h"
#include "../IOC/RecordAlarm.h"

#include "StreamPort.h"
#include "StreamProtocol.h"
#include "OSALMutex.h"
#include "OSALTask.h"
#include "PVRecord.h"
#include "RecordFields.h"
#include "IoScan.h"
#include "../RecordSupport/RecordConvert.h"
#include "../PVA/PVALog.h"
#include "../Registry/PARASRegistry.h"
#include "paras_config.h"
#if PARAS_RECORD_MBBO || PARAS_RECORD_MBBI
#include "../RecordSupport/MbbRecordSupport.h"
#endif

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <sstream>

using namespace paras::stream;
using pva::osal::LockGuard;

namespace {

/* ---- Per record state ------------------------------------------------- */

/**
 * @brief The result of running commands: ok, or the alarm status and why; and
 *        the value the last storing "in" read.
 */
struct Outcome
{
    bool ok = true;
    const char* status = 0;
    std::string detail;
    bool stored = false;
    Value value;
};


/**
 * @brief Per-record data of a "stream" record: its parsed link, protocol, port,
 *        I/O Intr scan list, the value and alarm of the last run, and the
 *        asynchronous completion.
 */
struct StreamRecord
{
    std::string name;
    std::string link, file, protocolName, portSpec;
    std::vector<std::string> args;
    Protocol protocol;
    Port* port = 0;
    paras::IoScanList scanList;

    /** @brief mutex guards what other tasks hand to the record: */
    pva::osal::IMutex* mutex = pva::osal::createMutex();

    /**
     * @brief I/O Intr: the last matching unsolicited message, from the port's
     *        listener task.
     */
    bool hasUnsolicited = false;
    std::string unsolicited;

    /**
     * @brief Asynchronous processing: the IOC's completion callback; the
     *        outcome of the protocol the port's worker ran, waiting for the
     *        completing processing; and a generation, bumped by every run, so
     *        the outcome of a run overtaken by a put is dropped instead of
     *        stored.
     */
    std::function<void()> completion;
    bool resultReady = false;
    Outcome staged;
    unsigned generation = 0;
    unsigned stagedGeneration = 0;

    /** @brief The alarm of the last processing, reported by deviceAlarm(). */
    int severity = 3;
    const char* status = "UDF";
    std::string message = "UDF: not processed yet";
    /**
     * @brief The device alarm currently on the record, so it can be cleared
     *        when the condition ends.
     */
    const char* raised = 0;
    int raisedSeverity = 0;

    /** @brief The data of record `n`. */
    explicit StreamRecord(const std::string& n) : name(n), scanList("stream " + n) {}
    /** @brief Frees the mutex. */
    ~StreamRecord() { delete mutex; }
    StreamRecord(const StreamRecord&) = delete;
    StreamRecord& operator=(const StreamRecord&) = delete;
};

/** @brief severity 0 (and status 0) clears the alarm. */
void setAlarm(StreamRecord& m, int severity, const char* status, const std::string& detail)
{
    m.severity = severity;
    m.status = status;
    m.message = status == 0 ? std::string()
              : detail.empty() ? std::string(status)
              : std::string(status) + ": " + detail;
}

/** @brief Protocol files, each read once however many records use it. */
std::shared_ptr<ProtocolFile> protocolFile(const std::string& path, std::string& error)
{
    static pva::osal::IMutex* mutex = pva::osal::createMutex();
    static std::map<std::string, std::shared_ptr<ProtocolFile>> files;
    LockGuard g(*mutex);
    std::map<std::string, std::shared_ptr<ProtocolFile>>::iterator it = files.find(path);
    if(it != files.end())
        return it->second;
    std::shared_ptr<ProtocolFile> f = std::make_shared<ProtocolFile>();
    if(!f->load(path, error))
        return std::shared_ptr<ProtocolFile>();
    files[path] = f;
    return f;
}

/** @brief "dbior stream": one line per port. */
std::string streamReport()
{
    std::ostringstream o;
    const std::vector<PortStats> all = Port::allStats();
    if(all.empty())
        o << "  no stream ports (no record uses DTYP \"stream\")\n";
    for(std::size_t k = 0; k < all.size(); ++k)
    {
        const PortStats& s = all[k];
        o << "  " << s.name;
        if(s.name != s.address)
            o << " (" << s.address << ")";
        o << "  " << (s.connected ? "connected" : "NOT connected") << "  writes " << s.writes << "  reads "
          << s.reads << "  timeouts " << s.timeouts << "  mismatches " << s.mismatches << "  unsolicited "
          << s.unsolicited << "  connects " << s.connects;
        if(!s.connected && !s.lastError.empty())
            o << "  (" << s.lastError << ")";
        o << "\n";
    }
    return o.str();
}

typedef std::string (*ReportFunction)();
ReportFunction g_report = &streamReport;

/* ---- Record values <-> protocol values ----------------------------- */

/**
 * @brief The first format of the commands of kind `op` that stores a value: it
 *        says how the value is meant (double, integer, enum, text).
 */
const Format* firstFormat(const std::vector<Command>& cmds, Command::Op op)
{
    for(std::size_t i = 0; i < cmds.size(); ++i)
        if(cmds[i].op == op)
            for(std::size_t k = 0; k < cmds[i].items.size(); ++k)
            {
                const Item& it = cmds[i].items[k];
                if(it.isFormat && !it.format.skip && it.format.conversion != '<')
                    return &it.format;
            }
    return 0;
}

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

/** @brief The record's enum index (value.index), 0 when it has none. */
int recordIndex(const PVRecord& record)
{
    const PVValue::Node* v = record.value.find("value.index");
    return v != 0 && v->kind == PVValue::Kind::Int32 ? v->int32Value : 0;
}

/** @brief The record's value as text (stringin/stringout), or "". */
std::string recordText(const PVRecord& record)
{
    const PVValue::Node* v = record.value.find("value");
    return v != 0 && v->kind == PVValue::Kind::String ? v->stringValue : std::string();
}

/**
 * @brief The value an "out" prints, from the record.
 *
 * With an integer format, ao and mbbo print RVAL (the record has converted VAL
 * with ESLO/EOFF or the state values); bo and mbbo with %{...} print the state
 * index.
 */
Value outputValue(DevStream::Kind kind, const PVRecord& record, const Format* f)
{
    Value v;
    const bool integer = f != 0 && f->isInteger() && f->conversion != '{';
    switch(kind)
    {
    case DevStream::Ao:
        v.number = recordNumber(record);
        v.integer = static_cast<long long>(std::llround(integer ? paras::fieldNumber(record, "RVAL", v.number)
                                                                : v.number));
        break;
    case DevStream::Bo:
    case DevStream::Mbbo:
        v.integer = recordIndex(record);
        if(kind == DevStream::Mbbo && integer)
            v.integer = static_cast<long long>(paras::fieldNumber(record, "RVAL", static_cast<double>(v.integer)));
        v.number = static_cast<double>(v.integer);
        break;
    case DevStream::Stringout:
    case DevStream::Stringin:
        v.text = recordText(record);
        v.isText = true;
        break;
    default:                            // longout, and inputs whose protocol prints the value
        v.number = recordNumber(record);
        v.integer = static_cast<long long>(std::llround(v.number));
        break;
    }
    return v;
}

/**
 * @brief ai/ao: a double (or text holding one) sets VAL; an integer sets RVAL
 *        for the record to convert.
 *
 * `initOutput` (\@init or an output's readback): convert here, since the
 * record's input conversion does not run.
 */
long storeAnalog(PVRecord& record, const Value& v, bool isDouble, bool initOutput, std::string& error)
{
    if(isDouble || v.isText)
    {
        double x = v.number;
        if(v.isText)
        {
            char* end = 0;
            x = std::strtod(v.text.c_str(), &end);
            if(end == v.text.c_str())
            {
                error = "'" + v.text + "' is not a number";
                return -1;
            }
        }
        record.value.setFloat64("value", x);
        return 0;
    }
    paras::setFieldNumber(record, "RVAL", static_cast<double>(v.integer));
    if(!initOutput)
        return kDeviceReadRaw;
    record.value.setFloat64("value", paras::rawToEngineering(record, static_cast<double>(v.integer)));
    return 0;
}

/**
 * @brief mbbi/mbbo: %{...} gives the state index; an integer is RVAL (matched
 *        against the state values by the record, or here for outputs).
 */
long storeMultiBit(PVRecord& record, const Value& v, bool isEnum, bool initOutput, std::string& error)
{
    if(isEnum)
    {
        if(v.integer < 0 || v.integer > 15)
        {
            error = "state " + std::to_string(v.integer) + " is not 0..15";
            return -1;
        }
        record.value.setInt32("value.index", static_cast<int32_t>(v.integer));
        return 0;
    }
    paras::setFieldNumber(record, "RVAL", static_cast<double>(v.integer));
#if PARAS_RECORD_MBBO || PARAS_RECORD_MBBI
    if(initOutput)
    {
        const int index = paras::mbbStateValuesDefined(record)
                        ? paras::mbbStateFromRaw(record, static_cast<uint32_t>(v.integer))
                        : static_cast<int>(v.integer);
        if(index < 0 || index > 15)
        {
            error = "device value " + std::to_string(v.integer) + " is no state of the record";
            return -1;
        }
        record.value.setInt32("value.index", index);
        return 0;
    }
#else
    (void)initOutput;
#endif
    return kDeviceReadRaw;
}

/**
 * @brief Store what an "in" read into the record.
 *
 * Returns the read() status (kDeviceReadRaw: the record converts RVAL), or -1
 * with a message when the value does not fit the record.
 */
long storeValue(DevStream::Kind kind, PVRecord& record, const Value& v, const Format* f, bool initOutput,
                std::string& error)
{
    const bool isDouble = f != 0 && f->isDouble();
    const bool isEnum = f != 0 && f->conversion == '{';
    switch(kind)
    {
    case DevStream::Ai:
    case DevStream::Ao:
        return storeAnalog(record, v, isDouble, initOutput, error);

    case DevStream::Longin:
    case DevStream::Longout:
    {
        const long long x = isDouble ? static_cast<long long>(std::llround(v.number)) : v.integer;
        if(x > 2147483647LL || x < -2147483648LL)
        {
            error = "value " + std::to_string(x) + " does not fit a 32-bit record";
            return -1;
        }
        record.value.setInt32("value", static_cast<int32_t>(x));
        return 0;
    }

    case DevStream::Bi:
    case DevStream::Bo:
    {
        /* %{...}: index 0 or 1. An integer: RVAL, masked by MASK if set;
         * any bit set is state 1. */
        long long x = v.integer;
        if(!isEnum)
        {
            const double mask = paras::fieldNumber(record, "MASK", 0);
            if(mask > 0)
                x &= static_cast<long long>(mask);
            paras::setFieldNumber(record, "RVAL", static_cast<double>(x));
        }
        record.value.setInt32("value.index", x != 0 ? 1 : 0);
        return 0;
    }

    case DevStream::Mbbi:
    case DevStream::Mbbo:
        return storeMultiBit(record, v, isEnum, initOutput, error);

    case DevStream::Stringin:
    case DevStream::Stringout:
    {
        std::string t = v.text;
        if(!v.isText)                   // a number read into a string record
        {
            char b[64];
            if(isDouble)
                std::snprintf(b, sizeof b, "%g", v.number);
            else
                std::snprintf(b, sizeof b, "%lld", v.integer);
            t = b;
        }
        if(t.size() > 39)
            t.resize(39);               // EPICS string fields hold 40 bytes
        record.value.setString("value", t);
        return 0;
    }
    }
    return 0;
}

/* ---- Running a protocol ------------------------------------------------ */

/** @brief Everything one run needs, so each command is a small function. */
struct Run
{
    StreamRecord& m;
    const Settings& settings;
    const Value& out;                   ///< what "out" prints
    const std::string* unsolicited;     ///< I/O Intr: the message the first "in" matches
    bool runHandlers;                   ///< false inside a handler (no nesting)
    bool flushed = false;               ///< stale input dropped before the first out
    bool afterOut = false;              ///< the next "in" waits ReplyTimeout, else ReadTimeout
    Outcome result;

    /**
     * @brief One run of a protocol for record `rec`: `value` is what out
     *        prints, `message` an unsolicited message for I/O Intr, `handlers`
     *        whether @-handlers may run.
     */
    Run(StreamRecord& rec, const Value& value, const std::string* message, bool handlers)
        : m(rec), settings(rec.protocol.settings), out(value), unsolicited(message), runHandlers(handlers) {}
};

/**
 * @brief Runs a protocol's commands in order (out, in, wait, event ...) on the
 *        port the record owns for this run; the first failure ends the run with
 *        its alarm (timeout, mismatch ...).
 */
Outcome runCommands(StreamRecord& m, const std::vector<Command>& cmds, const Value& out,
                    const std::string* unsolicited, bool runHandlers);

/**
 * @brief Fail the run with an alarm `status`.
 *
 * If the protocol has a handler for this failure (\@mismatch, \@replytimeout
 * ...), run it; a value it reads is kept (StreamDevice uses this to read an
 * error reply).
 */
void fail(Run& r, const char* status, const std::string& detail, const std::vector<Command>* handler)
{
    r.result.ok = false;
    r.result.status = status;
    r.result.detail = detail;
    if(std::strcmp(status, "COMM") != 0)    // COMM details come from the port already
        r.m.port->noteError(detail);
    if(r.runHandlers && handler != 0 && !handler->empty())
    {
        const Outcome h = runCommands(r.m, *handler, r.out, 0, false);
        if(h.stored)
        {
            r.result.stored = true;
            r.result.value = h.value;
        }
    }
}

/**
 * @brief Make sure the port is connected, waiting at most `timeoutMs`; a
 *        failure raises COMM.
 */
bool connect(Run& r, int timeoutMs)
{
    std::string error;
    if(r.m.port->ensureConnected(timeoutMs, error))
        return true;
    fail(r, "COMM", error, 0);
    return false;
}

/** @brief out: the formatted message plus OutTerminator. */
bool runOut(Run& r, const Command& c)
{
    if(!connect(r, 1000))
        return false;
    if(!r.flushed)
    {
        r.m.port->flushInput();
        r.flushed = true;
    }
    std::string bytes, error;
    if(!buildMessage(c.items, r.out, bytes, error))
    {
        fail(r, "WRITE", error, 0);
        return false;
    }
    bytes += r.settings.outTerminator;
    if(!r.m.port->write(bytes, r.settings.writeTimeoutMs, error))
    {
        fail(r, r.m.port->connected() ? "WRITE" : "COMM", error, &r.m.protocol.onWriteTimeout);
        return false;
    }
    r.afterOut = true;
    return true;
}

/** @brief in: read one message (or take the unsolicited one) and match it. */
bool runIn(Run& r, const Command& c, bool first)
{
    std::string message, error;
    if(first && r.unsolicited != 0)
    {
        message = *r.unsolicited;
    }
    else
    {
        if(!connect(r, 1000))
            return false;
        const Settings& s = r.settings;
        const int waitMs = r.afterOut ? s.replyTimeoutMs : s.readTimeoutMs;
        switch(r.m.port->read(s.inTerminator, waitMs, s.readTimeoutMs, s.maxInput, message, error))
        {
        case Port::Message:
            break;
        case Port::NoReply:
            fail(r, "TIMEOUT", "no reply within " + std::to_string(waitMs) + " ms", &r.m.protocol.onReplyTimeout);
            return false;
        case Port::Timeout:
            fail(r, "TIMEOUT", error, &r.m.protocol.onReadTimeout);
            return false;
        case Port::Closed:
            fail(r, "COMM", error, 0);
            return false;
        }
    }
    Value v;
    bool stored = false;
    if(!matchMessage(c.items, message, r.settings.extraInputError, v, stored, error))
    {
        r.m.port->countMismatch();
        fail(r, "CALC", error, &r.m.protocol.onMismatch);
        return false;
    }
    if(stored)
    {
        r.result.stored = true;
        r.result.value = v;
    }
    r.afterOut = false;
    return true;
}

/**
 * @brief The commands in order, until one fails.
 *
 * The caller owns the port.
 */
Outcome runCommands(StreamRecord& m, const std::vector<Command>& cmds, const Value& out,
                    const std::string* unsolicited, bool runHandlers)
{
    Run r(m, out, unsolicited, runHandlers);
    for(std::size_t i = 0; i < cmds.size(); ++i)
    {
        const Command& c = cmds[i];
        bool ok = true;
        switch(c.op)
        {
        case Command::Out:
            ok = runOut(r, c);
            break;
        case Command::In:
            ok = runIn(r, c, i == 0);
            break;
        case Command::Wait:
        case Command::Event:
            pva::osal::sleepMilliseconds(static_cast<unsigned int>(c.milliseconds));
            break;
        case Command::Connect:
            ok = connect(r, c.milliseconds);
            break;
        case Command::Disconnect:
            m.port->disconnect();
            break;
        }
        if(!ok)
            break;
    }
    return r.result;
}

/** @brief Own the port (up to LockTimeout) and run the commands. */
Outcome runProtocol(StreamRecord& m, const std::vector<Command>& cmds, const Value& out,
                    const std::string* unsolicited)
{
    PortOwner owner(*m.port, m.protocol.settings.lockTimeoutMs);
    if(!owner.owned())
    {
        Outcome r;
        r.ok = false;
        r.status = "COMM";
        r.detail = "port " + m.port->name() + " busy for " + std::to_string(m.protocol.settings.lockTimeoutMs) + " ms";
        return r;
    }
    return runCommands(m, cmds, out, unsolicited, true);
}

/* ---- The link -------------------------------------------------------------- */

/** @brief "a,b\,c" -> a, b,c: commas separate, a backslash escapes. */
std::vector<std::string> splitArgs(const std::string& text)
{
    std::vector<std::string> args;
    std::string cur;
    for(std::size_t i = 0; i < text.size(); ++i)
    {
        if(text[i] == '\\' && i + 1 < text.size())
            cur += text[++i];
        else if(text[i] == ',')
        {
            args.push_back(cur);
            cur.clear();
        }
        else
            cur += text[i];
    }
    args.push_back(cur);
    return args;
}

/** @brief The words of a link; spaces inside (...) do not split. */
bool linkWords(const std::string& link, std::vector<std::string>& words, std::string& error)
{
    std::size_t i = link.find_first_not_of(" \t");
    if(i != std::string::npos && link[i] == '@')
        ++i;
    std::string cur;
    int depth = 0;
    for(; i < link.size(); ++i)
    {
        const char c = link[i];
        if(c == '(')
            ++depth;
        else if(c == ')')
            --depth;
        if((c == ' ' || c == '\t') && depth == 0)
        {
            if(!cur.empty())
                words.push_back(cur);
            cur.clear();
        }
        else
            cur += c;
    }
    if(!cur.empty())
        words.push_back(cur);
    if(depth != 0)
    {
        error = "unbalanced parentheses in '" + link + "'";
        return false;
    }
    return true;
}

} // namespace

/**
 * @brief The link: "@\<file> \<protocol>[(args)] \<port>", as StreamDevice.
 */
bool DevStream::parseLink(const std::string& link, std::string& file, std::string& protocol,
                          std::vector<std::string>& args, std::string& port, std::string& error)
{
    std::vector<std::string> words;
    if(!linkWords(link, words, error))
        return false;
    if(words.size() == 4)
    {
        error = "a bus address after the port is not supported (one device per port): '" + link + "'";
        return false;
    }
    if(words.size() != 3)
    {
        error = "expected '@<file> <protocol>[(args)] <port>', not '" + link + "'";
        return false;
    }
    file = words[0];
    protocol = words[1];
    port = words[2];
    args.clear();
    const std::size_t open = protocol.find('(');
    if(open != std::string::npos)
    {
        if(protocol[protocol.size() - 1] != ')')
        {
            error = "text after the arguments of '" + protocol + "'";
            return false;
        }
        args = splitArgs(protocol.substr(open + 1, protocol.size() - open - 2));
        protocol.erase(open);
    }
    if(protocol.empty())
    {
        error = "no protocol name in '" + link + "'";
        return false;
    }
    return true;
}

/* ---- Device support entry points ------------------------------------- */

long DevStream::init(int after)
{
    if(after == 0)
        PARASRegistry::instance().add("driver-report", "stream", reinterpret_cast<void*>(&g_report));
    return 0;
}

void* DevStream::createPrivateData(PVRecord& record)
{
    return new StreamRecord(record.name);
}

/**
 * @brief Nothing is freed: ports may still call back, and records live as long
 *        as the IOC.
 */
void DevStream::destroyPrivateData(void* data)
{
    /* Kept: the port's listener may still call back for an I/O Intr record,
     * and records are not destroyed while the IOC runs (as Modbus). */
    (void)data;
}

/**
 * @brief Link -> protocol file -> protocol (with the record's arguments) ->
 *        port.
 *
 * `path` is the protocol file found.
 */
bool DevStream::prepare(void* privateData, std::string& path, std::string& error) const
{
    StreamRecord& m = *static_cast<StreamRecord*>(privateData);
    if(!parseLink(m.link, m.file, m.protocolName, m.args, m.portSpec, error))
        return false;
    path = findProtocolFile(m.file);
    if(path.empty())
    {
        error = "protocol file '" + m.file + "' not found (as given, or in STREAM_PROTOCOL_PATH)";
        return false;
    }
    std::shared_ptr<ProtocolFile> file = protocolFile(path, error);
    if(!file || !file->build(m.protocolName, m.args, m.protocol, error))
        return false;
    m.port = Port::get(m.portSpec, error);
    return m.port != 0;
}

/**
 * @brief Load the protocol, open the port, and run \@init if the protocol has
 *        it: an output then starts from the device's value (bumpless) and is
 *        defined (UDF cleared).
 *
 * A failing \@init is logged; the record keeps its value.
 */
long DevStream::initRecord(PVRecord& record, void* privateData)
{
    StreamRecord& m = *static_cast<StreamRecord*>(privateData);
    m.link = isOutput() ? record.deviceOutput : record.deviceInput;
    std::string error;

    std::string path;
    if(!prepare(&m, path, error))
    {
        PVA_LOG(LogLevel::ERROR, "stream %s: %s '%s': %s", record.name.c_str(), isOutput() ? "OUT" : "INP",
                m.link.c_str(), error.c_str());
        return -1;
    }
    PVA_LOG(LogLevel::INFO, "stream %s: %s %s on %s", record.name.c_str(), path.c_str(), m.protocolName.c_str(),
            m.port->address().c_str());

    /* @init: read the device's value, so an output starts from it (bumpless). */
    if(!m.protocol.onInit.empty())
    {
        const Outcome o = runProtocol(m, m.protocol.onInit, outputValue(kind_, record, 0), 0);
        if(!o.ok)
            PVA_LOG(LogLevel::WARN, "stream %s: @init failed (%s: %s); the record keeps its value",
                    record.name.c_str(), o.status, o.detail.c_str());
        else if(o.stored &&
                storeValue(kind_, record, o.value, firstFormat(m.protocol.onInit, Command::In), true, error) < 0)
            PVA_LOG(LogLevel::WARN, "stream %s: @init: %s", record.name.c_str(), error.c_str());
        else
            paras::clearUndefinedAlarm(record);   // defined: UDF 0, NO_ALARM (StreamDevice @init)
    }
    return 0;
}

/**
 * @brief I/O Intr.
 *
 * The port's listener task gets each unsolicited message; this record keeps
 * those that match its first "in" and asks to be processed. read() then uses
 * the kept message instead of reading the port.
 */
long DevStream::getIoIntInfo(int cmd, PVRecord& record, void* privateData, paras::IoScanList*& list)
{
    StreamRecord& m = *static_cast<StreamRecord*>(privateData);
    if(m.port == 0 || m.protocol.body.empty())
        return -1;
    if(m.protocol.body[0].op != Command::In)
    {
        PVA_LOG(LogLevel::ERROR, "stream %s: SCAN \"I/O Intr\" needs a protocol that starts with 'in' (%s starts "
                "with another command)", record.name.c_str(), m.protocolName.c_str());
        return -1;
    }
    if(cmd == 0)                        // added to I/O Intr (cmd 1: removed; the subscription stays)
    {
        StreamRecord* rec = &m;
        const std::vector<Item> items = m.protocol.body[0].items;
        const bool extraInputError = m.protocol.settings.extraInputError;
        m.port->subscribe([rec, items, extraInputError](const std::string& message) {
            Value unused;
            bool stored;
            std::string error;
            if(!matchMessage(items, message, extraInputError, unused, stored, error))
                return;                 // a message for another record
            {
                LockGuard g(*rec->mutex);
                rec->unsolicited = message;
                rec->hasUnsolicited = true;
            }
            rec->scanList.request();
        }, m.protocol.settings.inTerminator, m.protocol.settings.pollPeriodMs);
    }
    list = &m.scanList;
    return 0;
}

namespace {

/**
 * @brief The protocol run for one processing, synchronous or asynchronous
 *        (DeviceSupport.h, kDevicePending; PVRecord::asyncPhase):
 *
 *   AsyncStart     queue the protocol on the port's worker and return
 *                  kDevicePending; the worker stores the outcome and calls
 *                  the IOC's completion
 *   AsyncComplete  take that outcome (Taken), or nothing if a put overtook
 *                  the run (Dropped)
 *   AsyncNone      a put or DOL write: run now, in the caller's task
 *
 * An unsolicited message (I/O Intr) needs no port I/O and is always matched
 * at once.
 */
enum RunResult { Ran, Pending, Dropped };

/**
 * @brief A protocol takes time (it waits for the device's reply), so the record
 *        is asynchronous: the first processing starts the run on the port's
 *        task and returns "pending"; the completion processes the record again,
 *        which stores the result (DeviceSupport.h, asynchronous device
 *        support).
 */
RunResult run(StreamRecord& m, PVRecord::AsyncPhase phase, const Value& out, Outcome& o)
{
    std::string message;
    bool unsolicited = false;
    {
        LockGuard g(*m.mutex);
        if(m.hasUnsolicited)
        {
            message = m.unsolicited;
            m.hasUnsolicited = false;
            unsolicited = true;
        }
    }
    if(unsolicited)
    {
        o = runProtocol(m, m.protocol.body, out, &message);
        return Ran;
    }

    if(phase == PVRecord::AsyncComplete)
    {
        LockGuard g(*m.mutex);
        const bool current = m.resultReady && m.stagedGeneration == m.generation;
        m.resultReady = false;
        if(!current)
            return Dropped;
        o = m.staged;
        return Ran;
    }

    unsigned generation;
    {
        LockGuard g(*m.mutex);
        generation = ++m.generation;      // any outcome still to come is now stale
    }
    if(phase == PVRecord::AsyncStart && m.completion)
    {
        StreamRecord* rec = &m;
        const bool queued = m.port->submit([rec, out, generation]() {
            const Outcome result = runProtocol(*rec, rec->protocol.body, out, 0);
            {
                LockGuard g(*rec->mutex);
                rec->staged = result;
                rec->stagedGeneration = generation;
                rec->resultReady = true;
            }
            rec->completion();
        });
        if(queued)
            return Pending;
        o = Outcome();
        o.ok = false;
        o.status = "COMM";
        o.detail = "port " + m.port->name() + ": too many requests waiting";
        return Ran;
    }
    o = runProtocol(m, m.protocol.body, out, 0);
    return Ran;
}

} // namespace

/**
 * @brief An input record: run the protocol and store the value.
 *
 * On an error the value stays and the alarm says why.
 */
long DevStream::read(PVRecord& record, void* privateData)
{
    StreamRecord& m = *static_cast<StreamRecord*>(privateData);
    Outcome o;
    switch(run(m, record.asyncPhase, outputValue(kind_, record, 0), o))
    {
    case Pending: return kDevicePending;
    case Dropped: return 0;             // a put came in between: keep its result
    case Ran: break;
    }
    if(!o.ok)
    {
        setAlarm(m, 3, o.status, o.detail);
        return 0;                       // the value stays; the alarm says why
    }
    long rc = 0;
    if(o.stored)
    {
        std::string error;
        rc = storeValue(kind_, record, o.value, firstFormat(m.protocol.body, Command::In), false, error);
        if(rc < 0)
        {
            setAlarm(m, 3, "HWLIMIT", error);
            return 0;
        }
    }
    setAlarm(m, 0, 0, std::string());
    return rc;
}

/**
 * @brief An output record: run the protocol with the value.
 *
 * An output protocol may read back (out "WA %d"; in "%d";): that value is kept.
 */
long DevStream::write(PVRecord& record, void* privateData)
{
    StreamRecord& m = *static_cast<StreamRecord*>(privateData);
    Outcome o;
    switch(run(m, record.asyncPhase, outputValue(kind_, record, firstFormat(m.protocol.body, Command::Out)), o))
    {
    case Pending: return kDevicePending;
    case Dropped: return 0;
    case Ran: break;
    }
    if(!o.ok)
    {
        setAlarm(m, 3, o.status, o.detail);
        return 0;
    }
    /* An output protocol may read back (out "WA %d"; in "%d";): keep that value. */
    std::string error;
    if(o.stored &&
       storeValue(kind_, record, o.value, firstFormat(m.protocol.body, Command::In), true, error) < 0)
    {
        setAlarm(m, 2, "HWLIMIT", error);
        return 0;
    }
    setAlarm(m, 0, 0, std::string());
    return 0;
}

/** @brief Every stream record can run asynchronously; the IOC decides when. */
bool DevStream::asynchronous(void* privateData) const
{
    return static_cast<StreamRecord*>(privateData)->port != 0;
}

/**
 * @brief Keep the function that completes an asynchronous processing of this
 *        record.
 */
void DevStream::setCompletion(void* privateData, const std::function<void()>& done)
{
    static_cast<StreamRecord*>(privateData)->completion = done;
}

/**
 * @brief The IOC applies device alarms by maximize-severity: a new alarm
 *        replaces the one on the record only if more severe.
 *
 * So remember which alarm is really on the record, and clear exactly that one
 * when the run succeeds.
 */
int DevStream::deviceAlarm(void* privateData, const char*& status, std::string& message) const
{
    StreamRecord& m = *static_cast<StreamRecord*>(privateData);
    if(m.severity <= 0)
    {
        status = m.raised;              // the alarm to clear (0: none)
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
