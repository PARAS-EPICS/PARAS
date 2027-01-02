// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file devpsu.cpp
 * @brief Device support DTYP "psu" (the EPICS DSETs devAipsu ...):
 *
 *   record(ai, "$(P)CURR")    { field(DTYP, "psu") field(INP, "\@dev1 CURR_RB") field(SCAN, "1 second") }
 *   record(ao, "$(P)CURR:SP") { field(DTYP, "psu") field(OUT, "\@dev1 CURR") }
 *   record(bi, "$(P)ON")      { field(DTYP, "psu") field(INP, "\@dev1 ON_RB") ... }
 *   record(bo, "$(P)ON:SP")   { field(DTYP, "psu") field(OUT, "\@dev1 ON") ... }
 *
 * Link: "@\<device> \<channel>". Registered in psuModule.cpp; the DTYP
 * names are in psuSupport.dbd (dbLoadDatabase in st.cmd).
 */
#include "psuDevice.h"

#include "DeviceSupport.h"
#include "PVRecord.h"
#include "PVALog.h"

#include <sstream>
#include <string>

namespace {

/**
 * @brief The private data of one record: which device and channel it uses, and
 *        whether its last access failed (for the alarm).
 */
struct Link
{
    psu::Device* device = nullptr;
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
        PVA_LOG(LogLevel::ERROR, "%s: link must be \"@<device> <channel>\" (DTYP psu), got \"%s\"",
                record.name.c_str(), text.c_str());
        return false;
    }
    link.device = psu::findDevice(device);
    return true;
}

/** @brief What every psu device support shares. */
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

/**
 * @brief Input records (ai, bi, avgin): read() fetches the channel's value into
 *        the record.
 *
 * A failed read keeps the old value and sets `failed`, so deviceAlarm() raises
 * READ/INVALID after processing.
 */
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

/**
 * @brief Output records (ao, bo): write() sends the record's value to the
 *        device.
 *
 * Returning -1 fails the put; the client sees the error.
 */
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

/* Used by psuModule.cpp. */
/**
 * @brief A function-local static object: created on first call, shared by every
 *        record of that type.
 */
DeviceSupport* psu_devAi() { static DevIn  d(false); return &d; }
/** @brief The ao device support. */
DeviceSupport* psu_devAo() { static DevOut d(false); return &d; }
/** @brief The bi device support. */
DeviceSupport* psu_devBi() { static DevIn  d(true);  return &d; }
/** @brief The bo device support. */
DeviceSupport* psu_devBo() { static DevOut d(true);  return &d; }
/** @brief The avgin device support (one reading per processing). */
DeviceSupport* psu_devAvgin() { static DevIn d(false); return &d; }   // avgin: one reading in value
