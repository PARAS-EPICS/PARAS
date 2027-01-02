// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevRun.cpp
 * @brief DevRun.cpp: "pseqRun" device support, the run control records
 * (seqRunSetup; README "Runs"). Link: "\@FIELD":
 *   stringin   STATE ID SEQ MSG STEP GUARD
 *   stringout  CTRL (a control word), ADD ("sequence macros"), REMOVE (a run ID)
 *   waveform   CMDS BREAK TREE:PATH TREE:RESULT TREE:DUR TREE:MSG LOG
 *              QUEUE:ID QUEUE:SEQ QUEUE:MACROS QUEUE:WHO QUEUE:START QUEUE:STATE
 *              (FTVL STRING), COUNTS (FTVL DOUBLE)
 * A refused write fails the put with the runner's reason.
 */
#include "DevRun.h"

#include "SeqService.h"
#include "IoScan.h"
#include "PVRecord.h"
#include "PVALog.h"

using pseq::Runner;

namespace {

/**
 * @brief The run control's fields: the name used in the link ("\@STATE"), the
 *        record type it needs, and the Runner scan list that signals a change
 *        (-1 for the stringout records, which clients write).
 *
 * The TREE:* waveforms are parallel arrays, one element per step of the
 * sequence, as are the QUEUE:* ones, one element per queued run: a GUI shows
 * them as a table.
 */
struct RunField { const char* name; DevRun::Kind kind; int list; };

const RunField kRunFields[] = {
    { "STATE", DevRun::Stringin, Runner::STATE },   { "ID", DevRun::Stringin, Runner::ID },
    { "SEQ", DevRun::Stringin, Runner::SEQ },       { "MSG", DevRun::Stringin, Runner::MSG },
    { "STEP", DevRun::Stringin, Runner::STEP },     { "GUARD", DevRun::Stringin, Runner::GUARD },
    { "CTRL", DevRun::Stringout, -1 },              { "ADD", DevRun::Stringout, -1 },
    { "REMOVE", DevRun::Stringout, -1 },
    { "CMDS", DevRun::Waveform, Runner::CMDS },     { "BREAK", DevRun::Waveform, Runner::BREAK },
    { "TREE:PATH", DevRun::Waveform, Runner::TREE }, { "TREE:RESULT", DevRun::Waveform, Runner::TREE },
    { "TREE:DUR", DevRun::Waveform, Runner::TREE },  { "TREE:MSG", DevRun::Waveform, Runner::TREE },
    { "COUNTS", DevRun::Waveform, Runner::COUNTS }, { "LOG", DevRun::Waveform, Runner::LOG },
    { "QUEUE:ID", DevRun::Waveform, Runner::QUEUE }, { "QUEUE:SEQ", DevRun::Waveform, Runner::QUEUE },
    { "QUEUE:MACROS", DevRun::Waveform, Runner::QUEUE }, { "QUEUE:WHO", DevRun::Waveform, Runner::QUEUE },
    { "QUEUE:START", DevRun::Waveform, Runner::QUEUE }, { "QUEUE:STATE", DevRun::Waveform, Runner::QUEUE },
};

/**
 * @brief Per-record data of a run-control record: its field, and the reason of
 *        the last refused control.
 */
struct RunRecord
{
    const RunField* field = 0;
    std::string refusal;
};

/** @brief `s` without blanks and a leading @. */
std::string trimmed(const std::string& s)
{
    std::size_t a = s.find_first_not_of(" \t@");
    std::size_t b = s.find_last_not_of(" \t");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

/**
 * @brief A waveform holds at most NELM elements (maxArrayElements).
 *
 * For logs and lists the newest entries matter, so the oldest are dropped.
 */
void setStrings(PVRecord& record, std::vector<std::string> v)
{
    if(record.maxArrayElements != 0 && v.size() > record.maxArrayElements)
        v.erase(v.begin(), v.end() - static_cast<std::ptrdiff_t>(record.maxArrayElements));   // keep the newest
    if(PVValue::Node* n = record.value.find("value"))
        n->stringArrayValue = v;
}

} // namespace

void* DevRun::createPrivateData(PVRecord&)
{
    return new RunRecord();
}

void DevRun::destroyPrivateData(void* data)
{
    delete static_cast<RunRecord*>(data);
}

/**
 * @brief Checked at iocInit: the field name, that it suits this record type,
 *        that seqRunSetup ran, and that a waveform has the right FTVL.
 *
 * Then input records read once, so they have a value before the first change.
 */
long DevRun::initRecord(PVRecord& record, void* privateData)
{
    RunRecord& r = *static_cast<RunRecord*>(privateData);
    const std::string name = trimmed(kind_ == Stringout ? record.deviceOutput : record.deviceInput);
    for(std::size_t i = 0; i < sizeof kRunFields / sizeof kRunFields[0]; ++i)
        if(name == kRunFields[i].name)
            r.field = &kRunFields[i];
    if(r.field == 0 || r.field->kind != kind_)
    {
        PVA_LOG(LogLevel::ERROR, "pseqRun %s: '%s' is not a %s field of the run records\n", record.name.c_str(),
                name.c_str(), kind_ == Stringin ? "stringin" : kind_ == Stringout ? "stringout" : "waveform");
        return -1;
    }
    if(!pseq::Service::instance().runner().configured())
    {
        PVA_LOG(LogLevel::ERROR, "pseqRun %s: no run control (seqRunSetup)\n", record.name.c_str());
        return -1;
    }
    if(kind_ == Waveform)
    {
        const PVValue::Node* v = record.value.find("value");
        const bool doubles = std::string(r.field->name) == "COUNTS";
        if(v == 0 || v->kind != (doubles ? PVValue::Kind::DoubleArray : PVValue::Kind::StringArray))
        {
            PVA_LOG(LogLevel::ERROR, "pseqRun %s: %s needs FTVL \"%s\"\n", record.name.c_str(), r.field->name,
                    doubles ? "DOUBLE" : "STRING");
            return -1;
        }
    }
    if(kind_ != Stringout)
        read(record, privateData);
    return 0;
}

long DevRun::getIoIntInfo(int, PVRecord&, void* privateData, paras::IoScanList*& list)
{
    RunRecord& r = *static_cast<RunRecord*>(privateData);
    if(r.field == 0 || r.field->list < 0)
        return -1;
    list = &pseq::Service::instance().runner().list(static_cast<Runner::Field>(r.field->list));
    return 0;
}

/**
 * @brief One snapshot of the runner (taken under its lock), then the field this
 *        record shows.
 *
 * Runs on the IOC's I/O scan task after a Runner change.
 */
long DevRun::read(PVRecord& record, void* privateData)
{
    RunRecord& r = *static_cast<RunRecord*>(privateData);
    const Runner::Snapshot s = pseq::Service::instance().runner().snapshot();
    const std::string f = r.field->name;
    if(f == "STATE") record.value.setString("value", s.state);
    else if(f == "ID") record.value.setString("value", s.id);
    else if(f == "SEQ") record.value.setString("value", s.seq);
    else if(f == "MSG") record.value.setString("value", s.msg);
    else if(f == "STEP") record.value.setString("value", s.step);
    else if(f == "GUARD") record.value.setString("value", s.guard);
    else if(f == "CMDS") setStrings(record, s.cmds);
    else if(f == "BREAK") setStrings(record, s.breaks);
    else if(f == "TREE:PATH") setStrings(record, s.paths);
    else if(f == "TREE:RESULT") setStrings(record, s.results);
    else if(f == "TREE:DUR") setStrings(record, s.durations);
    else if(f == "TREE:MSG") setStrings(record, s.messages);
    else if(f == "LOG") setStrings(record, s.log);
    else if(f == "QUEUE:ID") setStrings(record, s.qId);
    else if(f == "QUEUE:SEQ") setStrings(record, s.qSeq);
    else if(f == "QUEUE:MACROS") setStrings(record, s.qMacros);
    else if(f == "QUEUE:WHO") setStrings(record, s.qWho);
    else if(f == "QUEUE:START") setStrings(record, s.qStart);
    else if(f == "QUEUE:STATE") setStrings(record, s.qState);
    else if(f == "COUNTS")
    {
        if(PVValue::Node* n = record.value.find("value"))
            n->doubleArrayValue = s.counts;
    }
    return 0;
}

/**
 * @brief A client put to CTRL, ADD or REMOVE.
 *
 * The runner checks it at once; a refusal fails the put and writeError() hands
 * the reason to the client.
 */
long DevRun::write(PVRecord& record, void* privateData)
{
    RunRecord& r = *static_cast<RunRecord*>(privateData);
    const PVValue::Node* v = record.value.find("value");
    const std::string text = v != 0 ? v->stringValue : std::string();
    const std::string f = r.field->name;
    Runner& runner = pseq::Service::instance().runner();
    /* The operator's identity is not known to device support yet (README,
     * "Not yet"); the log says where the request came from. */
    const std::string who = "a console";
    std::string error;
    bool ok;
    if(f == "CTRL")
        ok = runner.control(text, who, error);
    else if(f == "ADD")
        ok = runner.add(text, who, error);
    else
        ok = runner.remove(text, error);
    if(!ok)
    {
        r.refusal = error;
        PVA_LOG(LogLevel::INFO, "seqApp: %s refused: %s\n", record.name.c_str(), error.c_str());
        return -1;
    }
    r.refusal.clear();
    PVA_LOG(LogLevel::INFO, "seqApp: %s %s\n", record.name.c_str(), text.c_str());
    return 0;
}

std::string DevRun::writeError(void* privateData) const
{
    return static_cast<RunRecord*>(privateData)->refusal;
}
