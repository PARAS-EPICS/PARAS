// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevSeq.cpp
 * @brief DevSeq.cpp: "pseq" device support, the status records of a machine
 *        (DevSeq.h).
 */
#include "DevSeq.h"

#include "SeqService.h"
#include "IoScan.h"
#include "PVRecord.h"
#include "PVALog.h"

#include <sstream>

using pseq::MachineEntry;
using pseq::MachineStatus;

namespace {

/**
 * @brief The status fields a record can show. kFields gives, for each, the name
 *        used in the link ("\@cav-M1R1: STATE"), the record type it needs and
 *        the MachineStatus scan list that tells it to update (-1: none; CMD is
 *        written by clients, TYPE never changes).
 */
enum Field { F_STATE, F_CMD, F_CMDS, F_MSG, F_SINCE, F_TYPE, F_ENABLE, F_TRANS, F_DISC };

/**
 * @brief One machine field a record may serve: its name, the field, the record
 *        type it needs and its I/O Intr list.
 */
struct FieldInfo { const char* name; Field field; DevSeq::Kind kind; int list; };

const FieldInfo kFields[] = {
    { "STATE",  F_STATE,  DevSeq::Stringin,  MachineStatus::STATE },
    { "CMD",    F_CMD,    DevSeq::Stringout, -1 },
    { "CMDS",   F_CMDS,   DevSeq::Waveform,  MachineStatus::CMDS },
    { "MSG",    F_MSG,    DevSeq::Stringin,  MachineStatus::MSG },
    { "SINCE",  F_SINCE,  DevSeq::Stringin,  MachineStatus::SINCE },
    { "TYPE",   F_TYPE,   DevSeq::Stringin,  -1 },
    { "ENABLE", F_ENABLE, DevSeq::Bo,        MachineStatus::ENABLE },
    { "TRANS",  F_TRANS,  DevSeq::Longin,    MachineStatus::TRANS },
    { "DISC",   F_DISC,   DevSeq::Longin,    MachineStatus::DISC },
};

/** @brief The record type's name, for messages. */
const char* kindName(DevSeq::Kind k)
{
    switch(k)
    {
    case DevSeq::Stringin: return "stringin";
    case DevSeq::Stringout: return "stringout";
    case DevSeq::Waveform: return "waveform";
    case DevSeq::Bo: return "bo";
    case DevSeq::Longin: return "longin";
    }
    return "?";
}

/**
 * @brief The private data of one status record: which machine and field it
 *        shows, and the alarm it reports.
 *
 * "raised" remembers the alarm condition this record raised, so that when it
 * ends deviceAlarm() can name it and the IOC clears exactly that alarm
 * (DeviceSupport::deviceAlarm).
 */
struct SeqRecord
{
    MachineEntry* entry = 0;
    const FieldInfo* info = 0;
    /** @brief Alarm of the last processing (deviceAlarm), as DevGateway. */
    int severity = 0;
    const char* status = 0;
    std::string message;
    const char* raised = 0;
    int raisedSeverity = 0;
    std::string refusal;            ///< CMD: why the last put was refused
};

/**
 * @brief Set the record's alarm (message: status and detail; cleared at
 *        severity 0).
 */
void setAlarm(SeqRecord& r, int severity, const char* status, const std::string& detail)
{
    r.severity = severity;
    r.status = severity > 0 ? status : 0;
    r.message = severity > 0 ? (detail.empty() ? std::string(status) : std::string(status) + ": " + detail)
                             : std::string();
}

/* Copy the machine's published value into the record. */
/**
 * @brief Called from read() (and initRecord) on the IOC's scan task: takes a
 *        consistent copy (snapshot) of what the machine published and writes
 *        the field this record shows into its pvAccess value.
 *
 * STATE also sets an alarm: MAJOR in a fault state, MINOR while the machine is
 * disabled, so an alarm handler can watch the machines like any other PV.
 */
void copyStatus(PVRecord& record, SeqRecord& r)
{
    const MachineStatus::Snapshot s = r.entry->status->snapshot();
    switch(r.info->field)
    {
    case F_STATE:
        record.value.setString("value", s.state);
        if(s.fault || r.entry->status->isFaultState(s.state))
            setAlarm(r, 2, "STATE", "fault state " + s.state);
        else if(!s.enabled)
            setAlarm(r, 1, "DISABLE", "machine disabled");
        else
            setAlarm(r, 0, 0, std::string());
        break;
    case F_CMDS:
    {
        PVValue::Node* v = record.value.find("value");
        if(v != 0 && v->kind == PVValue::Kind::StringArray)
            // A waveform of strings (FTVL STRING): every command the current state
            // accepts, so a GUI can offer exactly those buttons.
            v->stringArrayValue = s.commands;
        break;
    }
    case F_MSG:
        record.value.setString("value", s.message);
        break;
    case F_SINCE:
        record.value.setString("value", s.since);
        break;
    case F_TYPE:
        record.value.setString("value", r.entry->type);
        break;
    case F_ENABLE:
        // A bo record's value is an enum: pvAccess keeps the chosen state in
        // value.index (0 ZNAM, 1 ONAM).
        record.value.setInt32("value.index", s.enabled ? 1 : 0);
        break;
    case F_TRANS:
        record.value.setInt32("value", static_cast<int32_t>(s.transitions > 2147483647u ? 2147483647u
                                                                                           : s.transitions));
        break;
    case F_DISC:
        record.value.setInt32("value", s.disconnected);
        break;
    case F_CMD:
        break;
    }
}

} // namespace

/**
 * @brief INP or OUT of a status record: "@\<machine> \<FIELD>".
 *
 * The leading '@' is optional; there must be exactly two words.
 */
bool parseSeqLink(const std::string& text, std::string& machine, std::string& field, std::string& error)
{
    std::istringstream in(text);
    std::string word;
    std::vector<std::string> words;
    while(in >> word)
        words.push_back(word);
    if(!words.empty() && !words[0].empty() && words[0][0] == '@')
        words[0].erase(0, 1);
    if(!words.empty() && words[0].empty())
        words.erase(words.begin());
    if(words.size() != 2)
    {
        error = "link must be \"@<machine> <FIELD>\": '" + text + "'";
        return false;
    }
    machine = words[0];
    field = words[1];
    return true;
}

/**
 * @brief Called once per device support, not per record.
 *
 * The machines start after iocInit's record initialisation (after == 1) so
 * their status records exist and are on their scan lists before the first
 * change arrives.
 */
long DevSeq::init(int after)
{
    if(after != 1)
        return 0;
    std::string error;
    if(!pseq::Service::instance().startAll(error))
    {
        PVA_LOG(LogLevel::ERROR, "seqApp: %s\n", error.c_str());
        return -1;
    }
    return 0;
}

void* DevSeq::createPrivateData(PVRecord&)
{
    return new SeqRecord();
}

void DevSeq::destroyPrivateData(void* data)
{
    delete static_cast<SeqRecord*>(data);
}

/**
 * @brief Each mistake in a status record (bad link, unknown machine or field,
 *        the wrong record type) is reported with the record's name and stops
 *        iocInit.
 */
long DevSeq::initRecord(PVRecord& record, void* privateData)
{
    SeqRecord& r = *static_cast<SeqRecord*>(privateData);
    const std::string& text = isOutput() ? record.deviceOutput : record.deviceInput;
    std::string machine, field, error;
    if(!parseSeqLink(text, machine, field, error))
    {
        PVA_LOG(LogLevel::ERROR, "pseq %s: %s\n", record.name.c_str(), error.c_str());
        return -1;
    }
    r.entry = pseq::Service::instance().find(machine);
    if(r.entry == 0)
    {
        PVA_LOG(LogLevel::ERROR, "pseq %s: no machine '%s' (seqLoad it first)\n", record.name.c_str(),
                machine.c_str());
        return -1;
    }
    for(std::size_t i = 0; i < sizeof kFields / sizeof kFields[0]; ++i)
        if(field == kFields[i].name)
            r.info = &kFields[i];
    if(r.info == 0)
    {
        PVA_LOG(LogLevel::ERROR, "pseq %s: unknown field '%s' (STATE CMD CMDS MSG SINCE TYPE ENABLE TRANS DISC)\n",
                record.name.c_str(), field.c_str());
        return -1;
    }
    if(r.info->kind != kind_)
    {
        PVA_LOG(LogLevel::ERROR, "pseq %s: %s needs a %s record, not %s\n", record.name.c_str(), field.c_str(),
                kindName(r.info->kind), kindName(kind_));
        return -1;
    }
    if(kind_ == Waveform)
    {
        const PVValue::Node* v = record.value.find("value");
        if(v == 0 || v->kind != PVValue::Kind::StringArray)
        {
            PVA_LOG(LogLevel::ERROR, "pseq %s: CMDS needs FTVL \"STRING\"\n", record.name.c_str());
            return -1;
        }
    }
    copyStatus(record, r);      // the value before the first update: "(not started)", TYPE, ...
    return 0;
}

/**
 * @brief Joins the record to the scan list of its field in MachineStatus; a
 *        change of that field then processes it.
 */
long DevSeq::getIoIntInfo(int cmd, PVRecord&, void* privateData, paras::IoScanList*& list)
{
    (void)cmd;
    SeqRecord& r = *static_cast<SeqRecord*>(privateData);
    if(r.info == 0 || r.info->list < 0)
        return -1;
    list = &r.entry->status->list(static_cast<MachineStatus::Field>(r.info->list));
    return 0;
}

long DevSeq::read(PVRecord& record, void* privateData)
{
    copyStatus(record, *static_cast<SeqRecord*>(privateData));
    return 0;
}

void DevSeq::setCompletion(void*, const std::function<void()>&)
{
    /* Never deferred: asynchronous() only marks I/O Intr processing (DevSeq.h). */
}

/**
 * @brief write() serves the two output records:
 *   ENABLE (bo)  processed either by a client put (enable or disable the
 *                machine) or by I/O Intr when the machine changed by itself;
 *                asyncPhase tells which (DevSeq.h, asynchronous())
 *   CMD          a command for the machine, checked at once: a refused
 *                command fails the put (return -1) and writeError() gives
 *                the reason, which the client sees as the put's error
 */
long DevSeq::write(PVRecord& record, void* privateData)
{
    SeqRecord& r = *static_cast<SeqRecord*>(privateData);
    if(kind_ == Bo)
    {
        if(record.asyncPhase == PVRecord::AsyncStart)
        {
            copyStatus(record, r);          // I/O Intr: follow the machine
            return 0;
        }
        const PVValue::Node* v = record.value.find("value.index");
        const bool on = v != 0 && v->int32Value != 0;
        r.entry->machine->setEnabled(on);
        PVA_LOG(LogLevel::INFO, "seqApp: %s %s by a put to %s\n", r.entry->def->machine.c_str(),
                on ? "enabled" : "disabled", record.name.c_str());
        return 0;
    }
    /* CMD: the command, checked against the current state at once. */
    const PVValue::Node* v = record.value.find("value");
    const std::string command = v != 0 ? v->stringValue : std::string();
    std::string error;
    if(command.empty())
    {
        r.refusal = "empty command";
        return -1;
    }
    if(!r.entry->machine->command(command, error))
    {
        r.refusal = error;
        PVA_LOG(LogLevel::INFO, "seqApp: %s refused: %s\n", record.name.c_str(), error.c_str());
        return -1;
    }
    r.refusal.clear();
    PVA_LOG(LogLevel::INFO, "seqApp: %s %s\n", record.name.c_str(), command.c_str());
    return 0;
}

std::string DevSeq::writeError(void* privateData) const
{
    return static_cast<SeqRecord*>(privateData)->refusal;
}

/**
 * @brief Called by the IOC after each processing.
 *
 * Returns the severity and sets status/message; with severity 0, status names
 * the condition that ended so the IOC clears that one alarm and leaves others
 * alone.
 */
int DevSeq::deviceAlarm(void* privateData, const char*& status, std::string& message) const
{
    SeqRecord& r = *static_cast<SeqRecord*>(privateData);
    if(r.severity <= 0)
    {
        status = r.raised;              // the condition that ends, so the IOC clears it
        r.raised = 0;
        r.raisedSeverity = 0;
        return 0;
    }
    status = r.status;
    message = r.message;
    if(r.raised == 0 || r.severity > r.raisedSeverity || r.raised != r.status)
    {
        r.raised = r.status;
        r.raisedSeverity = r.severity;
    }
    return r.severity;
}
