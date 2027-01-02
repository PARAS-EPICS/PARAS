// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file devPsu.cpp
 * @brief psuSupport device support (DTYP "PSU") and the module registration.
 *
 * Links name the port and the parameter:
 *   INP "\@PS1 CURR"   ai        measured current       (SCAN "I/O Intr")
 *   INP "\@PS1 VOLT"   ai        measured voltage       (SCAN "I/O Intr")
 *   INP "\@PS1 SETP"   ai        setpoint read back     (SCAN "I/O Intr")
 *   INP "\@PS1 OUTP"   bi        output state           (SCAN "I/O Intr")
 *   INP "\@PS1 IDN"    stringin  identification         (SCAN "I/O Intr")
 *   OUT "\@PS1 CURR"   ao        current setpoint
 *   OUT "\@PS1 OUTP"   bo        output off/on
 *
 * Readbacks come from the port's poll task (no I/O in the record's scan);
 * outputs send their command at once. A lost device puts the records in
 * INVALID/COMM alarm; a device error ("ERR ...") gives MAJOR/WRITE.
 */
#include "PsuDevice.h"

#include <paras/ParasFramework.h>
#include <PVRecord.h>
#include <PVALog.h>
#include <Shell/CommandRegistry.h>

#include <cstdio>
#include <sstream>

namespace {

/**
 * @brief What a record reads or writes: current, voltage, setpoint, output
 *        on/off, or the identity string.
 */
enum Param { CURR, VOLT, SETP, OUTP, IDN };

/**
 * @brief Per-record data: the port, the parameter and the alarm of the last
 *        processing.
 */
struct PsuRecord
{
    psu::PsuPort* port = 0;
    Param param = CURR;
    int severity = 0;               ///< alarm of the last processing
    const char* status = 0;
    std::string message;
};

/**
 * @brief The link: "@\<port> \<param>", param one of CURR VOLT SETP OUTP IDN;
 *        the port must be configured (psu::configurePort or --port).
 */
bool parseLink(const PVRecord& record, const std::string& link, PsuRecord& p)
{
    std::istringstream in(link.size() > 0 && link[0] == '@' ? link.substr(1) : link);
    std::string port, param;
    in >> port >> param;
    p.port = psu::findPort(port);
    if(p.port == 0)
    {
        PVA_LOG(LogLevel::ERROR, "%s: PSU port '%s' is not configured (psu::configurePort / --port)",
                record.name.c_str(), port.c_str());
        return false;
    }
    if(param == "CURR") p.param = CURR;
    else if(param == "VOLT") p.param = VOLT;
    else if(param == "SETP") p.param = SETP;
    else if(param == "OUTP") p.param = OUTP;
    else if(param == "IDN") p.param = IDN;
    else
    {
        PVA_LOG(LogLevel::ERROR, "%s: unknown PSU parameter '%s' (CURR VOLT SETP OUTP IDN)",
                record.name.c_str(), param.c_str());
        return false;
    }
    return true;
}

/**
 * @brief Set the record's alarm (the status is kept so the IOC can clear it
 *        later).
 */
void setAlarm(PsuRecord& p, int severity, const char* status, const std::string& message)
{
    p.severity = severity;
    if(status != 0)
        p.status = status;          // keep the last status so the IOC can clear it
    p.message = message;
}

/** @brief Common part of every PSU device support. */
class PsuBase : public DeviceSupport
{
public:
    void* createPrivateData(PVRecord&) override { return new PsuRecord(); }
    void destroyPrivateData(void* p) override { delete static_cast<PsuRecord*>(p); }

    /**
     * @brief init(1): every record is initialized; start the configured ports.
     */
    long init(int after) override
    {
        if(after == 1)
            for(psu::PsuPort* port : psu::allPorts())
                port->start();
        return 0;
    }

    long getIoIntInfo(int, PVRecord&, void* data, paras::IoScanList*& list) override
    {
        PsuRecord* p = static_cast<PsuRecord*>(data);
        list = p->port != 0 ? p->port->ioScanList() : 0;
        return list != 0 ? 0 : -1;
    }

    int deviceAlarm(void* data, const char*& status, std::string& message) const override
    {
        const PsuRecord* p = static_cast<const PsuRecord*>(data);
        status = p->status;
        message = p->message;
        return p->severity;
    }
};

/**
 * @brief DTYP "PSU" for input records (ai, bi, stringin): the latest readback.
 */
class DevPsuIn : public PsuBase
{
public:
    bool acceptsInputLink() const override { return true; }

    long initRecord(PVRecord& record, void* data) override
    {
        return parseLink(record, record.deviceInput, *static_cast<PsuRecord*>(data)) ? 0 : -1;
    }

    long read(PVRecord& record, void* data) override
    {
        PsuRecord& p = *static_cast<PsuRecord*>(data);
        const psu::Readback r = p.port->readback();
        if(!r.connected)
        {
            setAlarm(p, 3, "COMM", "no connection to " + p.port->address());
            return 0;                 // keep the last value; the alarm says why
        }
        setAlarm(p, 0, 0, std::string());
        bool ok = false;
        switch(p.param)
        {
        case CURR: ok = record.value.setFloat64("value", r.current); break;
        case VOLT: ok = record.value.setFloat64("value", r.voltage); break;
        case SETP: ok = record.value.setFloat64("value", r.setpoint); break;
        case OUTP: ok = record.value.setInt32("value.index", r.output); break;
        case IDN:  ok = record.value.setString("value", r.ident); break;
        }
        return ok ? 0 : -1;
    }
};

/**
 * @brief DTYP "PSU" for output records (ao, bo): a setpoint or output command
 *        sent to the supply.
 */
class DevPsuOut : public PsuBase
{
public:
    bool acceptsOutputLink() const override { return true; }

    long initRecord(PVRecord& record, void* data) override
    {
        PsuRecord& p = *static_cast<PsuRecord*>(data);
        if(!parseLink(record, record.deviceOutput, p))
            return -1;
        if(p.param != CURR && p.param != OUTP)
        {
            PVA_LOG(LogLevel::ERROR, "%s: PSU outputs are CURR and OUTP", record.name.c_str());
            return -1;
        }
        return 0;
    }

    long write(PVRecord& record, void* data) override
    {
        PsuRecord& p = *static_cast<PsuRecord*>(data);
        char cmd[64];
        if(p.param == CURR)
        {
            const PVValue::Node* v = record.value.find("value");
            if(v == 0)
                return -1;
            std::snprintf(cmd, sizeof(cmd), "CURR %.6g", v->float64Value);
        }
        else
        {
            const PVValue::Node* v = record.value.find("value.index");
            if(v == 0)
                return -1;
            std::snprintf(cmd, sizeof(cmd), "OUTP %d", v->int32Value != 0 ? 1 : 0);
        }
        std::string reply, error;
        if(!p.port->command(cmd, reply, error))
        {
            const bool comm = error.compare(0, 7, "device:") != 0;
            setAlarm(p, comm ? 3 : 2, comm ? "COMM" : "WRITE", error);
            return 0;
        }
        setAlarm(p, 0, 0, std::string());
        return 0;
    }
};

DevPsuIn s_psuIn;     ///< static lifetime: the framework keeps plain pointers
DevPsuOut s_psuOut;

} // namespace

/**
 * @brief Module psuSupport 1.0.0: registers the two device supports and their
 *        device() lines.
 */
PARAS_MODULE(psuSupport, "1.0.0")
{
    module.deviceSupport("devPsuIn", &s_psuIn);
    module.deviceSupport("devPsuOut", &s_psuOut);
    module.dbd("device(ai, CONSTANT, devPsuIn, \"PSU\")\n"
               "device(bi, CONSTANT, devPsuIn, \"PSU\")\n"
               "device(stringin, CONSTANT, devPsuIn, \"PSU\")\n"
               "device(ao, CONSTANT, devPsuOut, \"PSU\")\n"
               "device(bo, CONSTANT, devPsuOut, \"PSU\")\n");

#if PARAS_SHELL
    /* A module can add IOC shell commands too. */
    paras::shell::CommandInfo report;
    report.name = "psuReport";
    report.usage = "psuReport";
    report.description = "Show the PSU ports: address, connection, readbacks, polls and errors";
    report.handler = [](const std::vector<std::string>&, const paras::shell::CommandContext& ctx)
    {
        for(psu::PsuPort* port : psu::allPorts())
        {
            const psu::Readback r = port->readback();
            char line[256];
            std::snprintf(line, sizeof(line), "%-6s %-22s %-12s I=%.3f A  V=%.3f V  out=%d  polls=%lu errors=%lu\n",
                          port->name().c_str(), port->address().c_str(),
                          r.connected ? "connected" : "DISCONNECTED", r.current, r.voltage, r.output,
                          port->polls(), port->errors());
            ctx.write(line);
        }
        return 0;
    };
    module.ioc().shellCommands().add(report);
#endif
    return true;
}
