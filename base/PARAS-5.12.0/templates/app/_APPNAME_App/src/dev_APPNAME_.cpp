// SPDX-License-Identifier: _LICENSE_
/**
 * @file dev_APPNAME_.cpp
 * @brief Device support DTYP "_APPNAME_" (the EPICS DSETs devAi_APPNAME_ ...):
 *
 *   record(ai, "$(P)CURR")    { field(DTYP, "_APPNAME_") field(INP, "\@dev1 CURR_RB") field(SCAN, "1 second") }
 *   record(ao, "$(P)CURR:SP") { field(DTYP, "_APPNAME_") field(OUT, "\@dev1 CURR") }
 *   record(bi, "$(P)ON")      { field(DTYP, "_APPNAME_") field(INP, "\@dev1 ON_RB") ... }
 *   record(bo, "$(P)ON:SP")   { field(DTYP, "_APPNAME_") field(OUT, "\@dev1 ON") ... }
 *
 * Link: "@\<device> \<channel>". Registered in _APPNAME_Module.cpp; the DTYP
 * names are in _APPNAME_Support.dbd (dbLoadDatabase in st.cmd).
 */
#include "_APPNAME_Device.h"

#include "DeviceSupport.h"
#include "PVRecord.h"
#include "PVALog.h"

#include <sstream>
#include <string>

namespace {

/**
 * @brief Per-record data: the device and channel from INP/OUT, and whether the
 *        last I/O failed.
 */
struct Link
{
    _APPNAME_::Device* device = nullptr;
    std::string channel;
    bool failed = false;           ///< last I/O failed: INVALID alarm
};

/**
 * @brief Parse "\@device channel" into `link`.
 *
 * @return false with an error logged
 */
bool parse(const PVRecord& record, const std::string& text, Link& link)
{
    std::istringstream in(!text.empty() && text[0] == '@' ? text.substr(1) : text);
    std::string device;
    if(!(in >> device >> link.channel))
    {
        PVA_LOG(LogLevel::ERROR, "%s: link must be \"@<device> <channel>\" (DTYP _APPNAME_), got \"%s\"",
                record.name.c_str(), text.c_str());
        return false;
    }
    link.device = _APPNAME_::findDevice(device);
    return true;
}

/** @brief What every _APPNAME_ device support shares. */
class Base : public DeviceSupport
{
public:
    /** @brief binary: the record's value is an enum (bi, bo). */
    explicit Base(bool binary) : binary_(binary) {}

    void* createPrivateData(PVRecord&) override { return new Link(); }
    void destroyPrivateData(void* p) override { delete static_cast<Link*>(p); }

    int deviceAlarm(void* p, const char*& status, std::string& message) const override
    {
        const Link* link = static_cast<const Link*>(p);
        if(!link->failed)
            return 0;
        status = "READ";
        message = "no answer from " + link->device->name() + " " + link->channel;
        return 3;                                               // INVALID
    }

protected:
    bool binary_;                  ///< bi/bo: value.index, else value
};

/** @brief Input device support (ai, bi): read the channel. */
class DevIn : public Base
{
public:
    /** @brief For bi when `binary`. */
    explicit DevIn(bool binary) : Base(binary) {}
    bool acceptsInputLink() const override { return true; }

    long initRecord(PVRecord& record, void* p) override
    {
        return parse(record, record.deviceInput, *static_cast<Link*>(p)) ? 0 : -1;
    }

    long read(PVRecord& record, void* p) override
    {
        Link& link = *static_cast<Link*>(p);
        double v = 0;
        link.failed = !link.device->read(link.channel, v);
        if(link.failed)
            return 0;                                           // keep the value; alarm says why
        const bool ok = binary_ ? record.value.setInt32("value.index", v != 0 ? 1 : 0)
                                : record.value.setFloat64("value", v);
        return ok ? 0 : -1;
    }
};

/** @brief Output device support (ao, bo): write the channel. */
class DevOut : public Base
{
public:
    /** @brief For bo when `binary`. */
    explicit DevOut(bool binary) : Base(binary) {}
    bool acceptsOutputLink() const override { return true; }

    long initRecord(PVRecord& record, void* p) override
    {
        return parse(record, record.deviceOutput, *static_cast<Link*>(p)) ? 0 : -1;
    }

    long write(PVRecord& record, void* p) override
    {
        Link& link = *static_cast<Link*>(p);
        const PVValue::Node* n = record.value.find(binary_ ? "value.index" : "value");
        if(n == nullptr)
            return -1;
        const double v = binary_ ? static_cast<double>(n->int32Value) : n->float64Value;
        link.failed = !link.device->write(link.channel, v);
        return link.failed ? -1 : 0;
    }
};

} // namespace

/** @brief Used by _APPNAME_Module.cpp. */
DeviceSupport* _APPNAME__devAi() { static DevIn  d(false); return &d; }
/** @brief The ao device support. */
DeviceSupport* _APPNAME__devAo() { static DevOut d(false); return &d; }
/** @brief The bi device support. */
DeviceSupport* _APPNAME__devBi() { static DevIn  d(true);  return &d; }
/** @brief The bo device support. */
DeviceSupport* _APPNAME__devBo() { static DevOut d(true);  return &d; }
