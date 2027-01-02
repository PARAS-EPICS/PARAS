// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PARASIOC.cpp
 * @brief The IOC's record engine: what happens to a record from the .db file to
 *        every processing.
 *
 * Read with PARASIOC.h. The sections below follow a record's life:
 *
 *   loading      loadRecords() -> createInstance(): parse SCAN, EVNT, FLNK,
 *                find the record and device support (record type + DTYP),
 *                build the pvAccess structure (PVRecordFactory)
 *   init         initializeSupports(0), initRecordPass(0 and 1) for every
 *                record, initializeSupports(1), then PINI records process
 *                once (processAtInit)
 *   scanning     the scanner and I/O scan tasks call processRecord()
 *   processing   processChain(): input links -> processOne() -> output links
 *                -> forward link (FLNK), on the caller's task, one record at
 *                a time, each under its own lock
 *
 * processOne() in order (EPICS dbProcess):
 *   1. output records: write() hands the value to the device
 *   2. record support process(): read the device, convert, limit alarms
 *   3. clear UDF, apply LINK alarms (MS links) and the device's alarm
 *   4. time stamp (TSE), decide which monitor events to post (MDEL, ADEL)
 *   5. after the record is unlocked: publish to PVA/CA monitors
 */
#include "PARASIOC.h"
#include "AccessSecurity.h"
#include "RecordTimeStamp.h"
#include "RecordAlarm.h"

#include "PARASRecordInstance.h"
#include "RecordSupport.h"
#include "DeviceSupport.h"
#include "PVRecordFactory.h"
#include "RecordSupportRegistry.h"
#include "DeviceSupportRegistry.h"
#include "PVDatabase.h"
#include "ConstantLink.h"
#include "OSALEvent.h"
#include "OSALMutex.h"
#include "OSALTask.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include "../PVA/PVALog.h"
#include "../RecordSupport/AlarmStatus.h"

namespace {

/**
 * @brief Device alarm (DeviceSupport::deviceAlarm), maximize severity as EPICS
 *        recGblSetSevr: applied only when more severe than the alarm already
 *        set by record support or links.
 *
 * An alarm the device itself put on the record (`own`, its condition kept in
 * the instance) is the device's to change: a new condition or a lower severity
 * replaces it, and severity 0 clears it, whatever condition the device names
 * then.
 */
bool messageIs(const PVRecord& record, const std::string& status)
{
    const PVValue::Node* m = record.value.find("alarm.message");
    if(status.empty() || m == 0 || m->kind != PVValue::Kind::String)
        return false;
    const std::string& t = m->stringValue;
    return t.compare(0, status.size(), status) == 0 && (t.size() == status.size() || t[status.size()] == ':');
}

/**
 * @brief The device's own alarm (DeviceSupport::deviceAlarm) is combined with
 *        the record's alarm, the more severe winning (EPICS recGblSetSevr).
 *
 * `ownStatus` remembers what the device raised last, so the device can later
 * lower or clear exactly that alarm.
 */
void applyDeviceAlarm(PVRecord& record, const DeviceSupport& device, void* devicePrivate,
                      std::string& ownStatus)
{
    const char* status = 0;
    std::string message;
    const int severity = device.deviceAlarm(devicePrivate, status, message);
    const bool own = messageIs(record, ownStatus) || (status != 0 && messageIs(record, status));
    if(status == 0 && severity <= 0 && ownStatus.empty())
        return;
    if(severity <= 0 || status == 0)
    {
        /* The device's condition has ended: clear the alarm it raised, if
         * that alarm is still the record's (value alarms, evaluated by
         * record support, may have replaced it already). */
        if(own)
        {
            record.value.setInt32("alarm.severity", 0);
            record.value.setInt32("alarm.status", 0);
            record.value.setString("alarm.message", "NO_ALARM");
        }
        ownStatus.clear();
        return;
    }
    const PVValue::Node* current = record.value.find("alarm.severity");
    if(!own && current != 0 && current->kind == PVValue::Kind::Int32 && current->int32Value >= severity)
        return;
    record.value.setInt32("alarm.severity", severity > 3 ? 3 : severity);
    record.value.setInt32("alarm.status", paras::pvaAlarmStatus(status));
    /* The message starts with the condition ("COMM" or "COMM: detail"):
     * CA reads STAT from it, and the clearing above matches it. A device
     * text without it gets it in front, so CA shows COMM, not SOFT. */
    const std::size_t n = std::strlen(status);
    if(message.empty())
        message = status;
    else if(!(message.compare(0, n, status) == 0 && (message.size() == n || message[n] == ':')))
        message = std::string(status) + ": " + message;
    record.value.setString("alarm.message", message);
    ownStatus = status;
}


/**
 * @brief Longest forward-link chain followed from one processing request.
 *
 * EPICS has no fixed limit (PACT stops loops); this bounds stack use.
 */
const std::size_t MAX_FORWARD_LINK_DEPTH = 64;

/** @brief `text` without leading and trailing blanks and tabs. */
std::string trim(const std::string& text)
{
    const std::string::size_type first = text.find_first_not_of(" \t");
    if(first == std::string::npos)
        return std::string();
    const std::string::size_type last = text.find_last_not_of(" \t");
    return text.substr(first, last - first + 1);
}

/**
 * @brief Parse the SCAN field:
 *   Passive (or empty)               -> ScanPassive
 *   "I/O Intr"                       -> ScanIoIntr
 *   "Event"                          -> ScanEvent
 *   "\<number> second|s|ms|..."       -> ScanPeriodic, e.g. ".5 second",
 *                                       "1 second", "100 ms"
 * Case and spaces are ignored. Numbers are parsed in the classic "C"
 * locale, so ".5 second" means half a second whatever setlocale() says.
 */
bool validBinaryInitialValue(const DBRecordDef& def)
{
    if(def.type != "bi" && def.type != "bo")
        return true;
    std::map<std::string, std::string>::const_iterator it = def.fields.find("VAL");
    std::string raw = it == def.fields.end() ? "0" : it->second;
    const std::string::size_type first = raw.find_first_not_of(" \t\r\n");
    const std::string::size_type last = raw.find_last_not_of(" \t\r\n");
    raw = first == std::string::npos ? std::string() : raw.substr(first, last - first + 1);
    if(raw == "0" || raw == "1")
        return true;
    PVA_LOG(LogLevel::WARN,"Record %s (%s): invalid VAL '%s'; BI/BO requires exactly 0 or 1. Skipping this record.",
                def.name.c_str(), def.type.c_str(), raw.c_str());
    return false;
}

/**
 * @brief SCAN: "Passive", "I/O Intr", "Event", or a period ("1 second", ".1
 *        second", "2 seconds").
 *
 * Periods are rounded up to the scanner's tick.
 */
bool parseScan(const std::string& raw,
               PARASRecordInstance::ScanMode& mode,
               unsigned int& periodMs)
{
    std::string text;
    for(std::string::const_iterator it = raw.begin(); it != raw.end(); ++it)
    {
        if(!std::isspace(static_cast<unsigned char>(*it)))
            text += static_cast<char>(std::tolower(static_cast<unsigned char>(*it)));
    }

    periodMs = 0;
    if(text.empty() || text == "passive")
    {
        mode = PARASRecordInstance::ScanPassive;
        return true;
    }
    if(text == "i/ointr")
    {
        mode = PARASRecordInstance::ScanIoIntr;
        return true;
    }
    if(text == "event")
    {
        mode = PARASRecordInstance::ScanEvent;
        return true;
    }

    const std::string::size_type unitStart = text.find_first_not_of("0123456789.+-e");
    if(unitStart == std::string::npos || unitStart == 0)
        return false;

    double amount = 0.0;
    if(!paras::parseConstantDouble(text.substr(0, unitStart), amount) || amount <= 0.0)
        return false;

    const std::string unit = text.substr(unitStart);
    double milliseconds = 0.0;
    if(unit == "ms" || unit == "millisecond" || unit == "milliseconds")
        milliseconds = amount;
    else if(unit == "s" || unit == "sec" || unit == "second" || unit == "seconds")
        milliseconds = amount * 1000.0;
    else
        return false;

    if(milliseconds < 1.0 ||
       milliseconds > static_cast<double>(std::numeric_limits<unsigned int>::max()))
        return false;

    mode = PARASRecordInstance::ScanPeriodic;
    periodMs = static_cast<unsigned int>(milliseconds + 0.5);
    return true;
}

/**
 * @brief Parse a forward link: "NAME", "NAME.PROC", optionally followed by the
 *        EPICS modifiers PP, NPP, MS, NMS, MSS or MSI (accepted and ignored: a
 *        forward link always processes its target if that target is Passive).
 *
 * CA, CP and CPP name Channel Access links, which PARAS does not have.
 */
bool parseForwardLink(const std::string& raw, std::string& target, std::string& error)
{
    target.clear();
    const std::string text = trim(raw);
    if(text.empty())
        return true;

    std::string::size_type space = text.find_first_of(" \t");
    std::string name = text.substr(0, space);
    std::string rest = space == std::string::npos ? std::string() : text.substr(space);

    while(!(rest = trim(rest)).empty())
    {
        space = rest.find_first_of(" \t");
        const std::string modifier = rest.substr(0, space);
        rest = space == std::string::npos ? std::string() : rest.substr(space);
        if(modifier == "PP" || modifier == "NPP" || modifier == "MS" ||
           modifier == "NMS" || modifier == "MSS" || modifier == "MSI")
            continue;
        if(modifier == "CA" || modifier == "CP" || modifier == "CPP")
            error = "Channel Access links are not supported; FLNK must name a record in this IOC";
        else
            error = "unknown link modifier '" + modifier + "'";
        return false;
    }

    const std::string::size_type dot = name.find('.');
    if(dot != std::string::npos)
    {
        if(name.substr(dot) != ".PROC")
        {
            error = "FLNK must name a record or RECORD.PROC";
            return false;
        }
        name = name.substr(0, dot);
    }

    target = name;
    return true;
}

/** @brief "periodic", "I/O Intr", "Event" or "Passive" (for reports). */
const char* scanModeName(PARASRecordInstance::ScanMode mode)
{
    switch(mode)
    {
    case PARASRecordInstance::ScanPeriodic: return "periodic";
    case PARASRecordInstance::ScanIoIntr: return "I/O Intr";
    case PARASRecordInstance::ScanEvent: return "Event";
    default: return "Passive";
    }
}

} // anonymous namespace

/**
 * @brief The IOC engine over a record database: one periodic and one I/O Intr
 *        scan task per priority, created here and started by startScanner().
 */
PARASIOC::PARASIOC(PVDatabase& database)
    : cpDependents_(),
      worker_(0),
      workMutex_(pva::osal::createMutex()),
      workWake_(pva::osal::createEvent()),
      work_(),
      workerRunning_(false),
      database_(database),
      monitorPublisher_(),
      monitorEventPublisher_(),
      supportsInitialized_(false),
      devicesFinalized_(false)
{
    asyncGate_ = std::make_shared<AsyncGate>();
#if PARAS_SCANNER
    for(int p = 0; p < paras::IoScanList::kPriorities; ++p)
    {
        scanner_[p].reset(new paras::ScannerService(10, p));
        ioScan_[p].reset(new paras::IoScanService(p));
    }
#endif
}

/**
 * @brief Close the gate for asynchronous completions still to come from device
 *        tasks, then join every scan task before the records they use go.
 */
PARASIOC::~PARASIOC()
{
    /* Completions still to come from device tasks find the gate closed. */
    {
        pva::osal::LockGuard g(*asyncGate_->mutex);
        asyncGate_->alive = false;
    }
    /* Join every scan task before any callback target is destroyed. */
    stopScanner();
    delete workWake_;
    delete workMutex_;

    for(std::map<std::string, PARASRecordInstance*>::iterator it =
            records_.begin(); it != records_.end(); ++it)
        delete it->second;
    records_.clear();
}

// ---------------------------------------------------------------------------
// Initialization
// ---------------------------------------------------------------------------

/**
 * @brief Call init(after) of every record support and device support: after = 0
 *        before the records are made, 1 after (EPICS iocInit passes).
 *
 * @return false when one fails
 */
bool PARASIOC::initializeSupports(int after)
{
    if(after == 0)
    {
        if(supportsInitialized_)
            return true;

        const std::vector<RecordSupport*> recordSupports = RecordSupportRegistry::all();
        for(std::size_t i = 0; i < recordSupports.size(); ++i)
        {
            if(recordSupports[i]->init() != 0)
            {
                PVA_LOG(LogLevel::ERROR,"Record support init() failed");
                return false;
            }
        }

        const std::vector<DeviceSupport*> deviceSupports = DeviceSupportRegistry::all();
        for(std::size_t i = 0; i < deviceSupports.size(); ++i)
        {
            if(deviceSupports[i]->init(0) != 0)
            {
                PVA_LOG(LogLevel::ERROR,"Device support init(0) failed");
                return false;
            }
        }

        supportsInitialized_ = true;
        return true;
    }

    if(devicesFinalized_)
        return true;

    const std::vector<DeviceSupport*> deviceSupports = DeviceSupportRegistry::all();
    for(std::size_t i = 0; i < deviceSupports.size(); ++i)
    {
        if(deviceSupports[i]->init(1) != 0)
        {
            PVA_LOG(LogLevel::ERROR,"Device support init(1) failed");
            return false;
        }
    }

    devicesFinalized_ = true;
    return true;
}

/**
 * @brief Everything that needs only this record's own definition: SCAN, EVNT,
 *        FLNK syntax, the PVA representation, record and device support, link
 *        checks and private data.
 *
 * Called before pass 0.
 */
bool PARASIOC::createInstance(const DBRecordDef& def,
                              PARASRecordInstance& instance)
{
    PVA_LOG(LogLevel::INFO,"Loading record: %s (%s)", def.name.c_str(), def.type.c_str());

    instance.name = def.name;
    instance.type = def.type;

    // ---- SCAN, EVNT, FLNK ----------------------------------------------------
    std::map<std::string, std::string>::const_iterator field = def.fields.find("SCAN");
    if(field != def.fields.end() &&
       !parseScan(field->second, instance.scanMode, instance.scanPeriodMs))
    {
        PVA_LOG(LogLevel::ERROR,"Record %s: unsupported SCAN '%s'; use Passive, I/O Intr, "
                    "Event, or an interval such as \"1 second\" or \"100 ms\"",
                    def.name.c_str(), field->second.c_str());
        return false;
    }

#if !PARAS_SCANNER
    if(instance.scanMode != PARASRecordInstance::ScanPassive)
    {
        PVA_LOG(LogLevel::ERROR,"Record %s: SCAN '%s' needs the scanner component, which is "
                    "not built in (PARAS_SCANNER=n); use SCAN \"Passive\" or "
                    "rebuild with PARAS_SCANNER=y",
                    def.name.c_str(), field->second.c_str());
        return false;
    }
#endif

    /* PRIO: which scan task (LOW, MEDIUM, HIGH) processes the record, as in
     * EPICS; each runs at its own task priority (docs/PRIORITIES.md). */
    field = def.fields.find("PRIO");
    if(field != def.fields.end())
    {
        const std::string prio = trim(field->second);
        if(prio == "LOW" || prio == "0")
            instance.scanPriority = 0;
        else if(prio == "MEDIUM" || prio == "1")
            instance.scanPriority = 1;
        else if(prio == "HIGH" || prio == "2")
            instance.scanPriority = 2;
        else
        {
            PVA_LOG(LogLevel::ERROR,"Record %s: PRIO must be LOW, MEDIUM or HIGH, not '%s'",
                        def.name.c_str(), field->second.c_str());
            return false;
        }
    }

    if(instance.scanMode == PARASRecordInstance::ScanEvent)
    {
        field = def.fields.find("EVNT");
        instance.eventName = field == def.fields.end() ? std::string() : trim(field->second);
        if(instance.eventName.empty())
        {
            PVA_LOG(LogLevel::ERROR,"Record %s: SCAN \"Event\" needs an EVNT field", def.name.c_str());
            return false;
        }
    }

    field = def.fields.find("FLNK");
    if(field != def.fields.end())
    {
        std::string error;
        if(!parseForwardLink(field->second, instance.forwardLinkName, error))
        {
            PVA_LOG(LogLevel::ERROR,"Record %s: invalid FLNK '%s': %s",
                        def.name.c_str(), field->second.c_str(), error.c_str());
            return false;
        }
    }

    // ---- PVA representation ----------------------------------------------------
    if(!PVRecordFactory::create(def, instance.record))
    {
        PVA_LOG(LogLevel::ERROR,"PVRecordFactory failed for %s", def.name.c_str());
        return false;
    }

    /* Undefined until first processed: STAT UDF with severity UDFS, which
     * defaults to INVALID, as EPICS dbCommon. The factory sets UDF with
     * severity 0; processing clears it (clearUndefinedAlarm). */
    {
        const PVValue::Node* status = instance.record.value.find("alarm.status");
        const PVValue::Node* message = instance.record.value.find("alarm.message");
        if(status != 0 && status->kind == PVValue::Kind::Int32 && status->int32Value == 2 &&
           message != 0 && message->kind == PVValue::Kind::String && message->stringValue == "UDF")
        {
            std::map<std::string, std::string>::const_iterator u = def.fields.find("UDFS");
            const std::string t = u == def.fields.end() ? std::string("INVALID") : trim(u->second);
            const int udfs = (t == "NO_ALARM" || t == "0") ? 0 : (t == "MINOR" || t == "1") ? 1
                           : (t == "MAJOR" || t == "2") ? 2 : 3;
            instance.record.value.setInt32("alarm.severity", udfs);
        }
    }

    // ---- Record support, by record type ----------------------------------------
    instance.recordSupport = RecordSupportRegistry::find(def.type);
    if(instance.recordSupport == 0)
    {
        PVA_LOG(LogLevel::ERROR,"No record support for type '%s' in %s: the type is unknown, or "
                    "its PARAS_RECORD_* component is not built in this configuration",
                    def.type.c_str(), def.name.c_str());
        return false;
    }

    // ---- Device support, by record type + DTYP ---------------------------------
    // A record without DTYP (or with an empty one) uses "Soft Channel", as in
    // EPICS, where DTYP defaults to the first device support of the record
    // type, which is Soft Channel.
    field = def.fields.find("DTYP");
    const bool dtypGiven = field != def.fields.end() && !trim(field->second).empty();
    const std::string dtyp = dtypGiven ? field->second : std::string("Soft Channel");

    instance.deviceType = dtyp;
    instance.deviceSupport = DeviceSupportRegistry::find(def.type, dtyp);
    if(instance.deviceSupport == 0)
    {
        PVA_LOG(LogLevel::ERROR,"No device support for record type '%s' with DTYP '%s'%s in %s: "
                    "not declared in the loaded DBD, or its PARAS_DEVICE_* component "
                    "is not built in this configuration",
                    def.type.c_str(), dtyp.c_str(),
                    dtypGiven ? "" : " (the default for a record without DTYP)",
                    def.name.c_str());
        return false;
    }

    // ---- PINI: process at init --------------------------------------------------------
    field = def.fields.find("PINI");
    instance.processAtInit = false;
    if(field != def.fields.end())
    {
        const std::string pini = trim(field->second);
        if(pini == "YES" || pini == "1")
            instance.processAtInit = true;
        else if(!(pini.empty() || pini == "NO" || pini == "0"))
        {
            PVA_LOG(LogLevel::ERROR,"Record %s: PINI '%s' is not supported; use YES or NO. "
                        "RUN/RUNNING/PAUSE/PAUSED are not implemented.",
                        def.name.c_str(), field->second.c_str());
            return false;
        }
    }

    // ---- MDEL, ADEL: monitor deadbands ------------------------------------------------
    {
        const char* names[2] = { "MDEL", "ADEL" };
        double* targets[2] = { &instance.mdel, &instance.adel };
        for(int i = 0; i < 2; ++i)
        {
            field = def.fields.find(names[i]);
            *targets[i] = 0.0;
            if(field == def.fields.end() || trim(field->second).empty())
                continue;
            const std::string text = trim(field->second);
            char* end = 0;
            const double v = std::strtod(text.c_str(), &end);
            if(end == text.c_str() || *end != '\0')
            {
                PVA_LOG(LogLevel::ERROR,"Record %s: %s '%s' is not a number",
                            def.name.c_str(), names[i], field->second.c_str());
                return false;
            }
            *targets[i] = v;
        }
    }

    // ---- TSE: who sets the timestamp ------------------------------------------------
    field = def.fields.find("TSE");
    if(field == def.fields.end())
    {
        instance.timeStampEvent = instance.deviceSupport->providesTimeStamp()
            ? paras::TSE_DEVICE_TIME : paras::TSE_CURRENT_TIME;
    }
    else
    {
        const std::string tse = trim(field->second);
        if(tse == "0")
            instance.timeStampEvent = paras::TSE_CURRENT_TIME;
        else if(tse == "-2")
            instance.timeStampEvent = paras::TSE_DEVICE_TIME;
        else
        {
            PVA_LOG(LogLevel::ERROR,"Record %s: TSE '%s' is not supported; use 0 (IOC time, default) "
                        "or -2 (time set by device support). Event-system times are "
                        "not implemented.",
                        def.name.c_str(), field->second.c_str());
            return false;
        }
    }

    // ---- Database links (INP, OUT, DOL, INPA.., LNKn; IOC/PARASIOCLinks.cpp) --
    if(!setupLinks(def, instance, dtyp))
        return false;

    // ---- Links the device support would silently ignore -------------------------
    if(!instance.record.deviceInput.empty() &&
       !instance.deviceSupport->acceptsInputLink())
    {
        PVA_LOG(LogLevel::ERROR,"Record %s: INP '%s' is not supported for record type '%s' with "
                    "DTYP '%s'. CONSTANT INP is implemented only for ai and longin "
                    "Soft Channel records; remove the INP field.",
                    def.name.c_str(), instance.record.deviceInput.c_str(),
                    def.type.c_str(), dtyp.c_str());
        return false;
    }

    if(!instance.record.deviceOutput.empty() &&
       !instance.deviceSupport->acceptsOutputLink())
    {
        PVA_LOG(LogLevel::ERROR,"Record %s: OUT '%s' is not supported for record type '%s' with "
                    "DTYP '%s'. Output links are not implemented; remove the OUT field.",
                    def.name.c_str(), instance.record.deviceOutput.c_str(),
                    def.type.c_str(), dtyp.c_str());
        return false;
    }

    // ---- Private data ---------------------------------------------------------------
    instance.devicePrivate = instance.deviceSupport->createPrivateData(instance.record);
    if(instance.devicePrivate == 0 && instance.deviceSupport->usesPrivateData())
    {
        PVA_LOG(LogLevel::ERROR,"Failed to create device private data: %s", def.name.c_str());
        return false;
    }

    return true;
}

/**
 * @brief Pass 0: record-local initialization.
 *
 * Pass 1: initialization that may depend on other records, device support
 * initRecord(), and I/O interrupt binding.
 */
bool PARASIOC::initRecordPass(PARASRecordInstance& instance, int pass)
{
    if(instance.recordSupport->initRecord(instance.record, pass) != 0)
    {
        PVA_LOG(LogLevel::ERROR,"Record support init pass %d failed: %s", pass, instance.name.c_str());
        return false;
    }

    if(pass == 0)
        return true;

    if(instance.deviceSupport->initRecord(instance.record, instance.devicePrivate) != 0)
    {
        PVA_LOG(LogLevel::ERROR,"Device support initialization failed: %s", instance.name.c_str());
        return false;
    }
    if(instance.deviceSupport->asynchronous(instance.devicePrivate))
        enableAsync(instance);

    if(instance.scanMode == PARASRecordInstance::ScanIoIntr)
    {
        paras::IoScanList* list = 0;
        if(instance.deviceSupport->getIoIntInfo(0, instance.record,
                                                instance.devicePrivate, list) != 0 ||
           list == 0)
        {
            PVA_LOG(LogLevel::ERROR,"Record %s: SCAN \"I/O Intr\" is not supported by its device "
                        "support (get_ioint_info refused)", instance.name.c_str());
            return false;
        }
        instance.ioScanList = list;
    }

    PVA_LOG(LogLevel::INFO,"Record initialization successful: %s", instance.name.c_str());
    return true;
}

/**
 * @brief Resolve FLNK to the target record's instance (a missing target is an
 *        error, as in EPICS).
 */
bool PARASIOC::resolveForwardLink(PARASRecordInstance& instance,
                                  const std::vector<PARASRecordInstance*>& pending)
{
    if(instance.forwardLinkName.empty())
        return true;

    PARASRecordInstance* target = 0;
    const std::string& flnk = ownName(instance.forwardLinkName);
    for(std::size_t i = 0; i < pending.size() && target == 0; ++i)
        if(pending[i]->name == flnk)
            target = pending[i];
    if(target == 0)
        target = findRecord(instance.forwardLinkName);
    if(target == 0 && instance.forwardLinkName == instance.name)
        target = &instance;

    if(target == 0)
    {
        PVA_LOG(LogLevel::ERROR,"Record %s: FLNK target '%s' is not a record in this IOC",
                    instance.name.c_str(), instance.forwardLinkName.c_str());
        return false;
    }

    instance.forwardLink = target;
    return true;
}

/**
 * @brief All or nothing: if any record cannot be created, none of the new
 *        records is added, so a bad database never leaves a half-loaded IOC.
 */
bool PARASIOC::loadRecords(const std::vector<DBRecordDef>& defs)
{
    // A malformed BI/BO VAL is a bad record, not a process-level exception.
    // Filter these records before the transactional initialization of the
    // remaining database so one bad binary record does not prevent unrelated
    // records from starting.
    //
    // Records whose value is a pvData structure (ndarray/NTNDArray, structure,
    // structureArray) are served by PVA only. In an image without their record
    // support (a CA-only image, or one built without those components) they are
    // skipped with a warning, so one database serves CA-only, PVA-only and
    // CA+PVA images; the rest of the database loads as usual.
    std::vector<DBRecordDef> acceptedDefs;
    acceptedDefs.reserve(defs.size());
    std::size_t skippedPvaOnly = 0;
    for(std::size_t i = 0; i < defs.size(); ++i)
    {
        const std::string& type = defs[i].type;
        if((type == "ndarray" || type == "structure" || type == "structureArray") &&
           RecordSupportRegistry::find(type) == 0)
        {
            PVA_LOG(LogLevel::WARN, "Record %s: type '%s' is served by PVA only and is not built in this "
                    "image (CA-only, or PARAS_RECORD_* off): skipped", defs[i].name.c_str(), type.c_str());
            ++skippedPvaOnly;
            continue;
        }
        if(validBinaryInitialValue(defs[i]))
            acceptedDefs.push_back(defs[i]);
    }
    if(skippedPvaOnly != 0)
        PVA_LOG(LogLevel::WARN, "%u PVA-only record(s) skipped; %u record(s) to load",
                (unsigned)skippedPvaOnly, (unsigned)acceptedDefs.size());

    if(scanningRunning())
    {
        PVA_LOG(LogLevel::ERROR,"Cannot load records while scanning is running");
        return false;
    }

    // 1. RSET init(), DSET init(0)
    if(!initializeSupports(0))
        return false;

    std::vector<PARASRecordInstance*> pending;
    struct Cleanup
    {
        std::vector<PARASRecordInstance*>& list;
        explicit Cleanup(std::vector<PARASRecordInstance*>& l) : list(l) {}
        ~Cleanup()
        {
            for(std::size_t i = 0; i < list.size(); ++i)
                if(!list[i]->addedToDatabase)
                    delete list[i];
        }
    } cleanup(pending);

    // 2. Create every record; pass 0
    for(std::size_t i = 0; i < acceptedDefs.size(); ++i)
    {
        if(findRecord(acceptedDefs[i].name) != 0)
        {
            PVA_LOG(LogLevel::ERROR,"Record already exists: %s", acceptedDefs[i].name.c_str());
            return false;
        }
        for(std::size_t j = 0; j < pending.size(); ++j)
        {
            if(pending[j]->name == acceptedDefs[i].name)
            {
                PVA_LOG(LogLevel::ERROR,"Duplicate record in database: %s", acceptedDefs[i].name.c_str());
                return false;
            }
        }

        PARASRecordInstance* instance = new PARASRecordInstance();
        pending.push_back(instance);
        if(!createInstance(acceptedDefs[i], *instance) || !initRecordPass(*instance, 0))
            return false;
    }

    // 2b. alias() names, checked as EPICS does: an alias may not be a
    //     record's name or another alias. Links below may use them; on a
    //     failure they are taken back (AliasRollback).
    std::vector<std::pair<std::string, std::string> > newAliases;
    struct AliasRollback
    {
        std::map<std::string, std::string>& map;
        std::vector<std::pair<std::string, std::string> >& added;
        bool keep;
        ~AliasRollback()
        {
            if(!keep)
                for(std::size_t n = 0; n < added.size(); ++n)
                    map.erase(added[n].first);
        }
    } aliasRollback = { aliases_, newAliases, false };
    for(std::size_t i = 0; i < acceptedDefs.size(); ++i)
        for(std::size_t k = 0; k < acceptedDefs[i].aliases.size(); ++k)
        {
            const std::string& alias = acceptedDefs[i].aliases[k];
            bool taken = findRecord(alias) != 0 || aliases_.count(alias) != 0;
            for(std::size_t j = 0; j < pending.size() && !taken; ++j)
                taken = pending[j]->name == alias;
            if(taken)
            {
                PVA_LOG(LogLevel::ERROR,"alias(%s) of record %s: the name is already a record or an alias",
                        alias.c_str(), acceptedDefs[i].name.c_str());
                return false;
            }
            aliases_[alias] = acceptedDefs[i].name;
            newAliases.push_back(std::make_pair(alias, acceptedDefs[i].name));
        }
    // 3. Forward links and database links, now that every record exists
    for(std::size_t i = 0; i < pending.size(); ++i)
        if(!resolveForwardLink(*pending[i], pending) || !resolveLinks(*pending[i], pending))
            return false;

    // 4. Pass 1 for every record
    for(std::size_t i = 0; i < pending.size(); ++i)
        if(!initRecordPass(*pending[i], 1))
            return false;

    // 5. DSET init(1)
    if(!initializeSupports(1))
        return false;

    // 6. Add to PVDatabase and register scanning. Records added here are
    //    owned by records_; on a failure the IOC must not be started.
    for(std::size_t i = 0; i < pending.size(); ++i)
        if(!addRecord(*pending[i]))
            return false;
    aliasRollback.keep = true;
    for(std::size_t n = 0; n < newAliases.size(); ++n)
        if(!database_.addAlias(newAliases[n].first, newAliases[n].second))
        {
            PVA_LOG(LogLevel::ERROR,"alias(%s): cannot be added to the database",
                    newAliases[n].first.c_str());
            return false;
        }

    // 7. Group PVs (info(Q:group)), now that every member is in PVDatabase
    return buildGroups(defs);
}

bool PARASIOC::initializeRecord(const DBRecordDef& def,
                                PARASRecordInstance& instance)
{
    if(!initializeSupports(0))
        return false;
    return createInstance(def, instance) &&
           initRecordPass(instance, 0) &&
           initRecordPass(instance, 1);
}

/**
 * @brief Add one initialized record: at start-up only, so the scan tasks can
 *        read their tables without a lock.
 *
 * The PVRecord moves into the database.
 */
bool PARASIOC::addRecord(PARASRecordInstance& instance)
{
    const std::string name = instance.record.name;

    if(name.empty())
    {
        PVA_LOG(LogLevel::ERROR,"Cannot add record with empty name");
        return false;
    }
    if(records_.find(name) != records_.end())
    {
        PVA_LOG(LogLevel::ERROR,"Record already registered: %s", name.c_str());
        return false;
    }
    /* Registration is a startup-only operation, which keeps callback target
     * lifetimes simple and lets the scan tasks read their tables unlocked. */
    if(scanningRunning())
    {
        PVA_LOG(LogLevel::ERROR,"Cannot add record while scanning is running: %s", name.c_str());
        return false;
    }

    /* Single-record path: resolve FLNK against records already added. */
    if(!instance.forwardLinkName.empty() && instance.forwardLink == 0 &&
       !resolveForwardLink(instance, std::vector<PARASRecordInstance*>()))
        return false;

#if PARAS_SCANNER
    PARASRecordInstance* target = &instance;
    const std::function<void()> process = [this, target]() { this->processRecord(*target); };

    bool scheduled = true;
    switch(instance.scanMode)
    {
    case PARASRecordInstance::ScanPeriodic:
        scheduled = scanner_[instance.scanPriority]->registerPeriodic(name, instance.scanPeriodMs, process);
        break;
    case PARASRecordInstance::ScanIoIntr:
        scheduled = ioScan_[instance.scanPriority]->add(instance.ioScanList, name, process);
        break;
    case PARASRecordInstance::ScanEvent:
    {
        std::unique_ptr<paras::IoScanList>& list = eventLists_[instance.eventName];
        if(!list)
            list.reset(new paras::IoScanList("event " + instance.eventName));
        scheduled = ioScan_[instance.scanPriority]->add(list.get(), name, process);
        break;
    }
    default:
        break;
    }
    if(!scheduled)
    {
        PVA_LOG(LogLevel::ERROR,"Failed to register %s scanning for %s",
                    scanModeName(instance.scanMode), name.c_str());
        return false;
    }
#endif

    /* Transfer PVRecord ownership into PVDatabase. */
    if(!database_.add(std::move(instance.record)))
    {
#if PARAS_SCANNER
        scanner_[instance.scanPriority]->unregister(name);
        ioScan_[instance.scanPriority]->remove(name);
#endif
        PVA_LOG(LogLevel::ERROR,"Failed to add PV to database: %s", name.c_str());
        return false;
    }

    instance.addedToDatabase = true;
    records_[name] = &instance;
    initOrder_.push_back(&instance);

    char period[32] = "";
    if(instance.scanMode == PARASRecordInstance::ScanPeriodic)
        std::snprintf(period, sizeof(period), ", every %u ms", instance.scanPeriodMs);
    const std::string flnk = instance.forwardLinkName.empty()
        ? std::string() : ", FLNK " + instance.forwardLinkName;
    PVA_LOG(LogLevel::INFO, "PV added to database: %s (SCAN %s%s%s)", name.c_str(),
            scanModeName(instance.scanMode), period, flnk.c_str());
    return true;
}

// ---------------------------------------------------------------------------
// Scanning
// ---------------------------------------------------------------------------

/** @brief True while any periodic or I/O Intr scan task runs. */
bool PARASIOC::scanningRunning() const
{
#if PARAS_SCANNER
    for(int p = 0; p < paras::IoScanList::kPriorities; ++p)
        if(scanner_[p]->isRunning() || ioScan_[p]->isRunning())
            return true;
    return false;
#else
    return false;
#endif
}

/*
 * PINI YES: process each such record once, in database order. Runs when the
 * IOC starts (startScanner(), before scanning begins), not at database load,
 * so the application can set the clock between loading and starting; at
 * load time a FreeRTOS target usually has no network and no time yet.
 * Device support, value alarms, the timestamp and the forward link all run,
 * as at EPICS iocInit. A failure is reported; the record keeps its initial
 * value and UDF state. Each record is processed at most once, however often
 * the IOC is started.
 */
/**
 * @brief PINI "YES": process once when the IOC starts, in load order.
 *
 * Use it for setpoints, so their value is written to the device and they are
 * not left UDF INVALID.
 */
void PARASIOC::processAtInit()
{
    for(std::size_t i = 0; i < initOrder_.size(); ++i)
    {
        PARASRecordInstance* instance = initOrder_[i];
        if(!instance->processAtInit || instance->initProcessed)
            continue;
        instance->initProcessed = true;
        if(!processRecord(*instance))
            PVA_LOG(LogLevel::ERROR,"Record %s: processing at init (PINI) failed",
                        instance->name.c_str());
    }
}

/**
 * @brief Start the periodic and I/O Intr scan tasks and process the PINI
 *        records.
 */
bool PARASIOC::startScanner()
{
    if(!startWorker())
        return false;
    processAtInit();
#if PARAS_SCANNER
    for(int p = 0; p < paras::IoScanList::kPriorities; ++p)
    {
        if(!scanner_[p]->start() || !ioScan_[p]->start())
        {
            stopScanner();
            return false;
        }
    }
#endif
    return true;
}

/** @brief Stop every scan task, highest priority first, and wait for them. */
void PARASIOC::stopScanner()
{
#if PARAS_SCANNER
    for(int p = paras::IoScanList::kPriorities - 1; p >= 0; --p)
    {
        ioScan_[p]->stop();
        scanner_[p]->stop();
    }
#endif
    stopWorker();
}

bool PARASIOC::postEvent(const std::string& eventName)
{
#if PARAS_SCANNER
    std::map<std::string, std::unique_ptr<paras::IoScanList> >::iterator it =
        eventLists_.find(trim(eventName));
    if(it == eventLists_.end())
        return false;
    paras::scanIoRequest(it->second.get());
    return true;
#else
    (void)eventName;
    return false;
#endif
}

// ---------------------------------------------------------------------------
// Processing
// ---------------------------------------------------------------------------

/**
 * @brief Run record support processing while the record is locked, copy the
 *        result with its update sequence number, and publish after the lock is
 *        released.
 *
 * Publishing outside the record lock avoids lock-order coupling with the
 * network layer; the sequence number keeps monitor delivery ordered.
 */
bool PARASIOC::processOne(PARASRecordInstance& instance, const LinkInputs* inputs, bool completing,
                          bool* pending)
{
    if(instance.recordSupport == 0)
        return false;
    /* May the device defer its I/O this time? Only when it is asynchronous
     * and this is not the processing that completes earlier I/O. Active is
     * set before the device runs: its completion may come at once. */
    const bool mayDefer = instance.asyncCapable && !completing;
    if(mayDefer)
        instance.asyncState.store(PARASRecordInstance::AsyncActive);

    long status = -1;
    const TypeDef* processedType = 0;
    PVValue processedValue;
    uint64_t sequence = 0;
    uint16_t eventMask = 0;

    const bool found = database_.withRecord(
        instance.name,
        [&](PVRecord& record)
        {
            if(!instance.monitorState.initialized)
                paras::initMonitorState(instance.monitorState, record.value);
            if(inputs != 0)
                applyInputs(instance, record, *inputs, false);
            /* EPICS output records (ao, longout, bo, mbbo, mbboDirect,
             * stringout) convert and write on every processing, not only on
             * a put: drive limits, VAL -> RVAL (Raw Soft Channel OUT links),
             * device write. A put calls write() itself (putValue). */
            status = 0;
            record.asyncPhase = mayDefer ? PVRecord::AsyncStart
                              : completing ? PVRecord::AsyncComplete : PVRecord::AsyncNone;
            if(isOutputRecordType(instance.type) && instance.deviceSupport != 0)
                status = instance.recordSupport->write(record, instance.deviceSupport,
                                                       instance.devicePrivate);
            if(status == 0)
                status = instance.recordSupport->process(
                    record, instance.deviceSupport, instance.devicePrivate);
            record.asyncPhase = PVRecord::AsyncNone;
            if(status == 0)
            {
                paras::clearUndefinedAlarm(record);
                if(inputs != 0)
                    applyLinkAlarm(instance, record, *inputs);
                if(instance.deviceSupport != 0)
                    applyDeviceAlarm(record, *instance.deviceSupport, instance.devicePrivate, instance.deviceAlarmStatus);
                paras::stampProcessedRecord(record, instance.timeStampEvent);
                eventMask = paras::updateMonitorState(instance.monitorState, record.value,
                                                      instance.mdel, instance.adel);
                processedType = &record.type;
                processedValue = record.value;
                sequence = PVDatabase::nextUpdateSequence();
            }
        });

    if(status == kDevicePending)
    {
        /* I/O started: the record stays active until completeAsync(). */
        if(pending != 0)
            *pending = true;
        return true;
    }
    if(mayDefer || completing)
        instance.asyncState.store(PARASRecordInstance::AsyncIdle);
    if(!found)
    {
        PVA_LOG(LogLevel::ERROR,"PV not found in database: %s", instance.name.c_str());
        return false;
    }
    if(status != 0)
        return false;

    if(processedType != 0 && monitorPublisher_)
        monitorPublisher_(instance.name, *processedType, processedValue, sequence);
    if(processedType != 0 && eventMask != 0 && monitorEventPublisher_)
        monitorEventPublisher_(instance.name, *processedType, processedValue, sequence, eventMask);
    if(eventMask != 0)
        afterPost(instance, eventMask);
    return true;
}

/**
 * @brief EPICS dbScanFwdLink: the target is processed only if its SCAN is
 *        Passive, and, as in EPICS, whether or not this record's processing
 *        succeeded.
 *
 * `chain` holds every record processed by this request; a record already on it
 * is skipped, which plays the role of EPICS PACT in breaking loops.
 */
void PARASIOC::followForwardLink(PARASRecordInstance& instance,
                                 std::vector<const PARASRecordInstance*>& chain)
{
    PARASRecordInstance* target = instance.forwardLink;
    if(target == 0 || target->scanMode != PARASRecordInstance::ScanPassive)
        return;
    processChain(*target, chain);
}

/**
 * @brief dbProcess: input links first (processing PP targets), then the record,
 *        then output and forward links.
 *
 * A record already in this chain is not processed again (a loop is broken); one
 * whose I/O is still running (PACT) skips this scan, as in EPICS.
 */
bool PARASIOC::processChain(PARASRecordInstance& instance,
                            std::vector<const PARASRecordInstance*>& chain, bool completing)
{
    if(std::find(chain.begin(), chain.end(), &instance) != chain.end())
        return true;   // already processed in this chain: loop broken
    if(!completing && instance.asyncState.load() != PARASRecordInstance::AsyncIdle)
    {
        /* Its I/O is still running (EPICS: PACT set): this scan is skipped. */
        ++instance.asyncOverruns;
        return true;
    }
    if(chain.size() >= MAX_FORWARD_LINK_DEPTH)
    {
        PVA_LOG(LogLevel::ERROR,"Forward link chain longer than %u records at %s; stopped",
                    static_cast<unsigned>(MAX_FORWARD_LINK_DEPTH), instance.name.c_str());
        return false;
    }

    chain.push_back(&instance);
    /* Input links first (processing PP targets), then this record, then
     * its output links and forward links (IOC/PARASIOCLinks.cpp). The
     * completing processing does not read its inputs again: they were read
     * when the I/O started, as in EPICS. */
    const LinkInputs inputs = completing ? LinkInputs() : fetchInputs(instance, chain);
    bool pending = false;
    const bool ok = processOne(instance, completing ? 0 : &inputs, completing, &pending);
    if(pending)
        return true;   // links follow at completion
    if(ok)
        writeOutputs(instance, chain);
    followForwardLink(instance, chain);
    return ok;
}

/**
 * @brief Asynchronous device support (DeviceSupport.h, kDevicePending).
 *
 * The completion runs on the device's task: it only marks the record Done and
 * queues the completing processing on the IOC worker, so device tasks never
 * process records themselves.
 */
void PARASIOC::enableAsync(PARASRecordInstance& instance)
{
    instance.asyncCapable = true;
    std::shared_ptr<AsyncGate> gate = asyncGate_;
    PARASRecordInstance* target = &instance;
    instance.deviceSupport->setCompletion(instance.devicePrivate, [this, gate, target]() {
        pva::osal::LockGuard g(*gate->mutex);
        if(!gate->alive)
            return;
        int active = PARASRecordInstance::AsyncActive;
        if(!target->asyncState.compare_exchange_strong(active, PARASRecordInstance::AsyncDone))
            return;   // not waiting for a completion: ignore a stray one
        queueWork(0, [this, target]() { completeAsync(*target); }, 0);
    });
}

/**
 * @brief An asynchronous device finished (processing phase 2): complete the
 *        record's processing (alarms, monitors, forward link).
 */
void PARASIOC::completeAsync(PARASRecordInstance& instance)
{
    if(instance.asyncState.load() != PARASRecordInstance::AsyncDone)
        return;
    std::vector<const PARASRecordInstance*> chain;
    processChain(instance, chain, true);
}

bool PARASIOC::processRecord(PARASRecordInstance& instance)
{
    std::vector<const PARASRecordInstance*> chain;
    return processChain(instance, chain);
}

bool PARASIOC::processRecord(const std::string& name)
{
    PARASRecordInstance* instance = findRecord(name);
    return instance != 0 && processRecord(*instance);
}

/**
 * @brief The function called with every processed record, to post PVA monitors.
 */
void PARASIOC::setMonitorPublisher(const MonitorPublisher& publisher)
{
    monitorPublisher_ = publisher;
}

/**
 * @brief The function called with every monitor event (value, log, alarm),
 *        EPICS db_post_events style.
 */
void PARASIOC::setMonitorEventPublisher(const MonitorEventPublisher& publisher)
{
    monitorEventPublisher_ = publisher;
}

// ---------------------------------------------------------------------------
// Lookup and IProcessVariable
// ---------------------------------------------------------------------------

/** @brief Every record name, sorted. */
std::vector<std::string> PARASIOC::listRecordNames() const
{
    std::vector<std::string> names;
    names.reserve(records_.size());
    for(std::map<std::string, PARASRecordInstance*>::const_iterator it =
            records_.begin(); it != records_.end(); ++it)
        names.push_back(it->first);
    return names;
}

/**
 * @brief Run `fn` on the record `name` under its lock.
 *
 * @return false when there is no such record
 */
bool PARASIOC::withRecord(const std::string& name,
                          const std::function<void(const PVRecord&)>& fn) const
{
    const PVDatabase& readOnlyDatabase = database_;
    return readOnlyDatabase.withRecord(name, fn);
}

/**
 * @brief Access security for a client: the record's ASG group (its ASG field,
 *        DEFAULT when empty) and the field's level (VAL 0, others 1).
 *
 * A group PV: the lowest access of its members' records, so a group never reads
 * or writes more than its members allow.
 */
int PARASIOC::access(const std::string& name, const std::string& field,
                     const std::string& user, const std::string& host)
{
    paras::as::AccessSecurity& as = paras::as::AccessSecurity::instance();
    if(!as.active())
        return paras::as::ACCESS_RPC;
    const int level = paras::as::fieldLevel(field);
    std::vector<std::string> records;
    std::map<std::string, std::size_t>::const_iterator g = groupIndex_.find(name);
    if(g != groupIndex_.end())
    {
        const GroupPV& group = groups_[g->second];
        for(std::size_t i = 0; i < group.members.size(); ++i)
            records.push_back(group.members[i].record);
    }
    else
        records.push_back(ownName(name));
    int result = paras::as::ACCESS_RPC;
    for(std::size_t i = 0; i < records.size(); ++i)
    {
        std::string asg;
        if(!database_.withRecord(records[i], [&](const PVRecord& r)
           {
               std::map<std::string, std::string>::const_iterator f = r.fields.find("ASG");
               if(f != r.fields.end())
                   asg = f->second;
           }))
            return paras::as::ACCESS_NONE;
        const int a = as.access(asg, level, user, host);
        if(a < result)
            result = a;
    }
    return result;
}

/** @brief A record name or an alias to the record's own name. */
const std::string& PARASIOC::ownName(const std::string& name) const
{
    std::map<std::string, std::string>::const_iterator a = aliases_.find(name);
    return a == aliases_.end() ? name : a->second;
}

/** @brief The record instance for a name or alias, or null. */
PARASRecordInstance* PARASIOC::findRecord(const std::string& name)
{
    std::map<std::string, PARASRecordInstance*>::iterator it = records_.find(ownName(name));
    return it == records_.end() ? 0 : it->second;
}

/**
 * @brief Return a consistent snapshot of the named PV, copied under its lock.
 *
 * The protocol servers' side (IProcessVariable): a client GET copies the
 * record's current value; a PUT writes the value and processes the record.
 */
bool PARASIOC::get(const std::string& name, PVSnapshot& snapshot)
{
    const bool found = database_.withRecord(
        name,
        [&](const PVRecord& record)
        {
            snapshot.name = record.name;
            snapshot.type = &record.type;
            snapshot.value = record.value;
        });

    if(!found)
        PVA_LOG(LogLevel::ERROR,"PARASIOC::get(): PV not found: %s", name.c_str());
    return found;
}

/**
 * @brief Apply a client PUT through record support: merge (a PVA PUT may carry
 *        only some fields), write, process; on failure restore the value and
 *        resync private state without device I/O.
 *
 * The caller publishes the record itself; its forward link is followed here, as
 * an EPICS put to VAL would.
 */
bool PARASIOC::put(const std::string& name, const PVValue& value)
{
    std::string error;
    return put(name, value, error);
}

bool PARASIOC::put(const std::string& name, const PVValue& value, std::string& error)
{
    PARASRecordInstance* instance = findRecord(name);
    if(instance == 0)
    {
        std::map<std::string, std::size_t>::const_iterator g = groupIndex_.find(name);
        return g != groupIndex_.end() && putGroup(g->second, value);
    }
    if(instance->recordSupport == 0)
        return false;
    std::vector<const PARASRecordInstance*> chain;
    return putChain(*instance, value, chain, &error);
}

/**
 * @brief A client put: read the input links (with OMSL closed_loop, DOL
 *        overrides the value written), merge the value (enum puts must be a
 *        valid index; the ZNAM/ONAM labels cannot be changed), process the
 *        record, then its links as in processChain.
 */
bool PARASIOC::putChain(PARASRecordInstance& target, const PVValue& value,
                        std::vector<const PARASRecordInstance*>& chain, std::string* error)
{
    PARASRecordInstance* instance = &target;
    const std::string& name = instance->name;
    if(instance->recordSupport == 0)
        return false;
    if(std::find(chain.begin(), chain.end(), instance) == chain.end())
        chain.push_back(instance);
    /* Input links, as for any processing: a calc recomputes from fresh
     * inputs, and with OMSL closed_loop DOL overrides the value written. */
    const LinkInputs inputs = fetchInputs(*instance, chain);

    bool processed = false;
    uint16_t putEventMask = 0;
    const TypeDef* putType = 0;
    PVValue putValue;
    uint64_t putSequence = 0;
    const bool found = database_.withRecord(
        name,
        [&](PVRecord& record)
        {
            PVValue previous = record.value;
            if(!instance->monitorState.initialized)
                paras::initMonitorState(instance->monitorState, previous);

            // NTEnum-backed BI/BO records expose value.choices as ZNAM/ONAM
            // labels, not writable process state. A full-structure PUT may
            // include choices, so preserve the server-owned labels around the
            // merge. Require a correctly typed binary index in every enum PUT.
            const PVValue::Node* previousChoices = previous.find("value.choices");
            const PVValue::Node* incomingIndex = value.find("value.index");
            const PVValue::Node* incomingChoices = value.find("value.choices");
            if(previousChoices != 0)
            {
                // bi/bo: exactly 0 or 1; mbbi/mbbo: a state index 0..15.
                const int32_t maxIndex =
                    (instance->type == "mbbi" || instance->type == "mbbo") ? 15 : 1;
                if(incomingIndex == 0 ||
                   incomingIndex->kind != PVValue::Kind::Int32 ||
                   incomingIndex->int32Value < 0 || incomingIndex->int32Value > maxIndex)
                    return;

                // Full-structure writes may echo choices, but may not redefine
                // them. Reject mismatched or malformed labels instead of
                // accepting a metadata mutation or silently coercing it.
                if(incomingChoices != 0 &&
                   (incomingChoices->kind != PVValue::Kind::StringArray ||
                    incomingChoices->stringArrayValue != previousChoices->stringArrayValue))
                    return;
            }

            record.value.mergeFrom(value);
            if(previousChoices != 0)
            {
                PVValue::Node* choices = record.value.find("value.choices");
                if(choices != 0) *choices = *previousChoices;
            }
            applyInputs(*instance, record, inputs, false);

            if(instance->recordSupport->write(record, instance->deviceSupport,
                                              instance->devicePrivate) != 0 ||
               instance->recordSupport->process(record, instance->deviceSupport,
                                                instance->devicePrivate) != 0)
            {
                if(error != 0 && instance->deviceSupport != 0)
                    *error = instance->deviceSupport->writeError(instance->devicePrivate);
                record.value = previous;
                if(instance->deviceSupport != 0)
                    instance->deviceSupport->syncPrivateState(record, instance->devicePrivate);
                return;
            }
            paras::clearUndefinedAlarm(record);
            applyLinkAlarm(*instance, record, inputs);
            if(instance->deviceSupport != 0)
                applyDeviceAlarm(record, *instance->deviceSupport, instance->devicePrivate, instance->deviceAlarmStatus);
            paras::stampProcessedRecord(record, instance->timeStampEvent);
            processed = true;
            putEventMask = paras::updateMonitorState(instance->monitorState, record.value,
                                                     instance->mdel, instance->adel);
            if(putEventMask != 0 && monitorEventPublisher_)
            {
                putType = &record.type;
                putValue = record.value;
                putSequence = PVDatabase::nextUpdateSequence();
            }
        });

    if(!found || !processed)
        return false;

    /* The record a put processes is published here (event publisher only;
     * the MonitorPublisher keeps its old contract: scan and forward links). */
    if(putType != 0)
        monitorEventPublisher_(name, *putType, putValue, putSequence, putEventMask);
    if(putEventMask != 0)
        afterPost(*instance, putEventMask);

    writeOutputs(*instance, chain);
    followForwardLink(*instance, chain);
    return true;
}
