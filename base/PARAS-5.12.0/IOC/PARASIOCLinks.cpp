// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PARASIOCLinks.cpp
 * @brief Database links between records (EPICS dbLink semantics, PARAS
 *        locking).
 *
 * Which fields are links, per record type:
 *
 *   calc, calcout   INPA..INPL -> A..L            calcout: OUT <- OVAL
 *   fanout          SELL -> SELN                  LNK0..LNKF processed
 *   dfanout         DOL -> VAL, SELL -> SELN      OUTA..OUTP <- VAL
 *   seq             DOL0..DOLF -> DO0..DOF, SELL  LNK0..LNKF <- DO0..DOF (after DLYn)
 *   ai longin bi mbbi mbbiDirect stringin         INP -> VAL (RVAL for Raw Soft Channel)
 *   ao longout bo mbbo mbboDirect stringout       DOL -> VAL (OMSL closed_loop),
 *                                                 OUT <- VAL (RVAL for Raw Soft Channel)
 *
 * Processing a record (PARASIOC::processChain):
 *   1. input links: a PP link processes its target first if the target is
 *      Passive; then the target field is read under the target's lock;
 *   2. the record is processed under its own lock with the values applied;
 *      a failed input link raises a LINK alarm (INVALID), an MS link carries
 *      the source's severity;
 *   3. output links are written: a PP link to a Passive target puts and
 *      processes it, NPP only writes; links to .PROC process the target;
 *   4. forward links (FLNK, fanout LNKn) process Passive targets.
 * Locks are never nested: each record is locked on its own, as in a single
 * PARAS record processing. `chain` (every record of this request) breaks
 * loops as EPICS PACT does.
 *
 * CP / CPP input links: when the source posts a value or alarm event, the
 * dependent record is processed on the IOC worker task (CPP: only if the
 * dependent is Passive). The worker also runs delayed seq and calcout
 * outputs.
 */

#include "PARASIOC.h"

#include "DeviceSupport.h"
#include "MonitorDeadband.h"
#include "OSALEvent.h"
#include "OSALMutex.h"
#include "OSALTask.h"
#include "PVDatabase.h"
#include "PVRecord.h"
#include "RecordFields.h"
#include "AlarmStatus.h"
#include "RecordSupport.h"
#include "RecordTimeStamp.h"
#include "../PVA/PVALog.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {

typedef PARASRecordInstance::LinkBinding Binding;


const char* const kConditions[] = {
    "NO_ALARM", "READ", "WRITE", "HIHI", "HIGH", "LOLO", "LOW", "STATE",
    "COS", "COMM", "TIMEOUT", "HWLIMIT", "CALC", "SCAN", "LINK", "SOFT",
    "BAD_SUB", "UDF", "DISABLE", "SIMM", "READ_ACCESS", "WRITE_ACCESS" };
const char* const kSeverities[] = { "NO_ALARM", "MINOR", "MAJOR", "INVALID" };

const char kHex[] = "0123456789ABCDEF";

/**
 * @brief True for the input record types whose VAL an input link may fill (ai,
 *        longin, bi, mbbi, mbbiDirect, stringin).
 */
bool isInputType(const std::string& t)
{
    return t == "ai" || t == "longin" || t == "bi" || t == "mbbi" || t == "mbbiDirect" ||
           t == "stringin";
}

/**
 * @brief True for the output record types (ao, longout, bo, mbbo, mbboDirect,
 *        stringout).
 */
bool isOutputType(const std::string& t)
{
    return t == "ao" || t == "longout" || t == "bo" || t == "mbbo" || t == "mbboDirect" ||
           t == "stringout";
}

} // namespace

bool isOutputRecordType(const std::string& t) { return isOutputType(t); }

namespace {

/** @brief True when the record is SCAN Passive. */
bool isPassive(const PARASRecordInstance& r)
{
    return r.scanMode == PARASRecordInstance::ScanPassive;
}

/**
 * @brief True when `r` is already being processed in this chain (no record
 *        processes twice in one chain, as in EPICS).
 */
bool inChain(const std::vector<const PARASRecordInstance*>& chain, const PARASRecordInstance* r)
{
    return std::find(chain.begin(), chain.end(), r) != chain.end();
}

/**
 * @brief A number as link text: whole numbers without a decimal point, others
 *        with 15 digits.
 */
std::string formatNumber(double v)
{
    char buf[40];
    if(std::isfinite(v) && v == std::floor(v) && std::fabs(v) < 1e15)
        std::snprintf(buf, sizeof buf, "%.0f", v);
    else
        std::snprintf(buf, sizeof buf, "%.15g", v);
    return buf;
}

/**
 * @brief Which links of a SELM/SELN/mask selection (fanout, dfanout, seq) fire:
 *        All, Specified (link number SELN), Mask (bit n of SELN selects link
 *        n).
 */
bool selected(const PVRecord& r, int index)
{
    const std::string selm = paras::fieldText(r, "SELM", "All");
    const long seln = static_cast<long>(paras::fieldNumber(r, "SELN", 0));
    if(selm == "Specified" || selm == "1")
        return seln == index;
    if(selm == "Mask" || selm == "2")
        return index < 31 && ((seln >> index) & 1);
    return true;
}

} // namespace

// ===========================================================================
// Set-up (createInstance) and resolution (loadRecords)
// ===========================================================================

bool PARASIOC::setupLinks(const DBRecordDef& def, PARASRecordInstance& instance,
                          const std::string& dtyp)
{
    const std::string& type = def.type;
    const bool raw = dtyp.find("Raw") != std::string::npos;
    bool ok = true;

    struct Adder
    {
        const DBRecordDef& def;
        PARASRecordInstance& instance;
        bool& ok;
        /* Parse `field`; keep it if it is a database link. A numeric
         * constant initializes `value` (calc INPA "5" sets A = 5). */
        bool add(std::vector<Binding>& list, const std::string& field,
                 const std::string& value, int index)
        {
            std::map<std::string, std::string>::const_iterator f = def.fields.find(field);
            if(f == def.fields.end())
                return false;
            Binding b;
            std::string error;
            if(!paras::parseDbLink(f->second, b.link, error))
            {
                PVA_LOG(LogLevel::ERROR, "Record %s: %s: %s", def.name.c_str(), field.c_str(),
                        error.c_str());
                ok = false;
                return false;
            }
            if(b.link.type == paras::DbLink::CONSTANT && b.link.isNumber && value != "VAL" &&
               value != "RVAL")
                paras::setFieldNumber(instance.record, value, b.link.number);
            if(b.link.type != paras::DbLink::DATABASE)
                return false;
            b.field = field;
            b.value = value;
            b.index = index;
            list.push_back(b);
            /* The IOC writes a database OUT link itself (calcout, ao, ...). */
            if(field == "OUT")
                instance.record.deviceOutput.clear();
            return true;
        }
    } adder = { def, instance, ok };

    if(type == "calc" || type == "calcout")
    {
        for(int k = 0; k < 12; ++k)
            adder.add(instance.inputLinks, std::string("INP") + static_cast<char>('A' + k),
                      std::string(1, static_cast<char>('A' + k)), k);
        if(type == "calcout")
            adder.add(instance.outputLinks, "OUT", "OVAL", 0);
    }
    else if(type == "fanout")
    {
        adder.add(instance.inputLinks, "SELL", "SELN", 0);
        for(int k = 0; k < 16; ++k)
            adder.add(instance.processLinks, std::string("LNK") + kHex[k], "", k);
    }
    else if(type == "dfanout")
    {
        adder.add(instance.inputLinks, "DOL", "VAL", 0);
        adder.add(instance.inputLinks, "SELL", "SELN", 0);
        for(int k = 0; k < 16; ++k)
            adder.add(instance.outputLinks, std::string("OUT") + static_cast<char>('A' + k), "VAL", k);
    }
    else if(type == "seq")
    {
        adder.add(instance.inputLinks, "SELL", "SELN", 0);
        for(int k = 0; k < 16; ++k)
        {
            adder.add(instance.inputLinks, std::string("DOL") + kHex[k], std::string("DO") + kHex[k], k);
            adder.add(instance.outputLinks, std::string("LNK") + kHex[k], std::string("DO") + kHex[k], k);
        }
    }
    else if(isInputType(type))
    {
        if(adder.add(instance.inputLinks, "INP", raw ? "RVAL" : "VAL", 0))
        {
            if(!instance.deviceSupport->acceptsInputLink())
            {
                PVA_LOG(LogLevel::ERROR, "Record %s: INP '%s' is a database link; DTYP '%s' does not read links "
                        "(use \"Soft Channel\" or \"Raw Soft Channel\")",
                        def.name.c_str(), instance.record.deviceInput.c_str(), dtyp.c_str());
                return false;
            }
            instance.record.deviceInput.clear();   // read by the IOC, not the device
        }
    }
    else if(isOutputType(type))
    {
        const std::string omsl = paras::fieldText(instance.record, "OMSL", "supervisory");
        if(omsl == "closed_loop" || omsl == "1")
            adder.add(instance.inputLinks, "DOL", "VAL", 0);
        if(adder.add(instance.outputLinks, "OUT", raw ? "RVAL" : "VAL", 0))
            instance.record.deviceOutput.clear();  // written by the IOC, not the device
    }
    return ok;
}

/**
 * @brief At iocInit: parse every link field of the record (INP, DOL, INPA..,
 *        OUT, LNK0..) into a DbLink, find the target record, and remember it.
 *
 * A link naming a record that does not exist is an error here, not a surprise
 * at the first processing. CP/CPP input links are also registered with their
 * source (cpDependents_), so the source's changes can process this record.
 */
bool PARASIOC::resolveLinks(PARASRecordInstance& instance,
                            const std::vector<PARASRecordInstance*>& pending)
{
    std::vector<Binding>* lists[3] = { &instance.inputLinks, &instance.outputLinks, &instance.processLinks };
    for(int l = 0; l < 3; ++l)
    {
        for(std::size_t i = 0; i < lists[l]->size(); ++i)
        {
            Binding& b = (*lists[l])[i];
            b.target = 0;
            for(std::size_t j = 0; j < pending.size() && b.target == 0; ++j)
                if(pending[j]->name == ownName(b.link.record))
                    b.target = pending[j];
            if(b.target == 0)
                b.target = findRecord(b.link.record);
            if(b.target == 0)
            {
                PVA_LOG(LogLevel::WARN, "Record %s: %s '%s': no record '%s' in this IOC; the link "
                        "is not connected (LINK alarm when read)",
                        instance.name.c_str(), b.field.c_str(), b.link.text.c_str(),
                        b.link.record.c_str());
                continue;
            }
            if(l == 0 && b.link.cp)
                cpDependents_[b.target].push_back(&instance);
        }
    }
    return true;
}

// ===========================================================================
// Reading: input links
// ===========================================================================

/**
 * @brief Read field `field` of `target` for an input link, with its alarm.
 *
 * @return false when the field cannot be read
 */
bool PARASIOC::readLinkField(PARASRecordInstance& target, const std::string& field, LinkValue& out)
{
    out = LinkValue();
    const PVDatabase& db = database_;
    db.withRecord(target.name, [&](const PVRecord& r)
    {
        const PVValue::Node* sev = r.value.find("alarm.severity");
        out.severity = (sev != 0 && sev->kind == PVValue::Kind::Int32) ? sev->int32Value : 0;
        const PVValue::Node* st = r.value.find("alarm.status");
        out.status = (st != 0 && st->kind == PVValue::Kind::Int32) ? st->int32Value : 0;
        const PVValue::Node* msg = r.value.find("alarm.message");
        out.message = (msg != 0 && msg->kind == PVValue::Kind::String) ? msg->stringValue : std::string();
        if(field == "VAL")
        {
            const PVValue::Node* v = r.value.find("value");
            if(v == 0)
                return;
            switch(v->kind)
            {
            case PVValue::Kind::Float64: out.number = v->float64Value; break;
            case PVValue::Kind::Int32:   out.number = v->int32Value; break;
            case PVValue::Kind::Int64:   out.number = static_cast<double>(v->int64Value); break;
            case PVValue::Kind::String:
            {
                out.text = v->stringValue;
                out.isText = true;
                char* end = 0;
                out.number = std::strtod(out.text.c_str(), &end);
                break;
            }
            case PVValue::Kind::DoubleArray:
                out.number = v->doubleArrayValue.empty() ? 0.0 : v->doubleArrayValue[0];
                break;
            case PVValue::Kind::Structure:
            {
                const PVValue::Node* index = r.value.find("value.index");
                const PVValue::Node* choices = r.value.find("value.choices");
                if(index == 0 || index->kind != PVValue::Kind::Int32)
                    return;
                out.number = index->int32Value;
                if(choices != 0 && choices->kind == PVValue::Kind::StringArray &&
                   index->int32Value >= 0 &&
                   static_cast<std::size_t>(index->int32Value) < choices->stringArrayValue.size())
                    out.text = choices->stringArrayValue[index->int32Value];
                break;
            }
            default:
                return;
            }
            out.ok = true;
            return;
        }
        if(field == "SEVR")
        {
            out.number = out.severity;
            out.text = kSeverities[out.severity >= 0 && out.severity <= 3 ? out.severity : 3];
            out.ok = true;
            return;
        }
        if(field == "STAT")
        {
            const PVValue::Node* m = r.value.find("alarm.message");
            const std::string message = (m != 0 && m->kind == PVValue::Kind::String) ? m->stringValue : "";
            /* "COMM" or "COMM: detail" (device alarms carry a detail), as CA. */
            const std::string condition = message.substr(0, message.find(':'));
            out.number = 0;
            for(int k = 0; k < 22; ++k)
                if(condition == kConditions[k])
                    out.number = k;
            out.text = condition;
            out.ok = true;
            return;
        }
        if(field == "NAME")
        {
            out.text = target.name;
            out.isText = true;
            out.ok = true;
            return;
        }
        if(paras::hasField(r, field))
        {
            out.text = paras::fieldText(r, field);
            char* end = 0;
            out.number = std::strtod(out.text.c_str(), &end);
            out.isText = (end == out.text.c_str() || *end != '\0');
            out.ok = true;
            return;
        }
        if(field == "SELN" || field.size() == 1 || field.compare(0, 2, "DO") == 0 || field == "OVAL")
        {
            out.number = 0;   // a numeric field not set yet reads as 0
            out.ok = true;
        }
    });
    return out.ok;
}

/**
 * @brief Step 1 of processing a record: read its input links.
 *
 * A PP link to a passive record processes that record first (unless it is
 * already in this chain), then its value and alarm are read. The values are
 * collected before this record is locked, so two records never hold each
 * other's locks.
 */
PARASIOC::LinkInputs PARASIOC::fetchInputs(PARASRecordInstance& instance,
                                           std::vector<const PARASRecordInstance*>& chain)
{
    LinkInputs inputs;
    for(std::size_t i = 0; i < instance.inputLinks.size(); ++i)
    {
        const Binding& b = instance.inputLinks[i];
        LinkValue v;
        v.ms = b.link.ms;
        v.msMode = b.link.msMode;
        if(b.target != 0)
        {
            if(b.link.pp && isPassive(*b.target) && !inChain(chain, b.target))
                processChain(*b.target, chain);
            readLinkField(*b.target, b.link.field, v);
            v.ms = b.link.ms;
            v.msMode = b.link.msMode;
        }
        inputs.push_back(std::make_pair(&b, v));
    }
    return inputs;
}

/**
 * @brief Copy the fetched values into the record's fields (A..L, VAL, RVAL ...)
 *        while it is locked.
 */
void PARASIOC::applyInputs(PARASRecordInstance& instance, PVRecord& record, const LinkInputs& inputs,
                           bool writeDol)
{
    bool dolApplied = false;
    for(std::size_t i = 0; i < inputs.size(); ++i)
    {
        const Binding& b = *inputs[i].first;
        const LinkValue& v = inputs[i].second;
        if(!v.ok)
            continue;
        if(b.value == "VAL")
        {
            PVValue::Node* node = record.value.find("value");
            if(node == 0)
                continue;
            switch(node->kind)
            {
            case PVValue::Kind::Float64: node->float64Value = v.number; break;
            case PVValue::Kind::Int32:
                node->int32Value = std::isfinite(v.number) ? static_cast<int32_t>(v.number) : 0;
                break;
            case PVValue::Kind::String:
                node->stringValue = v.isText || !v.text.empty() ? v.text : formatNumber(v.number);
                break;
            case PVValue::Kind::Structure:
            {
                PVValue::Node* index = record.value.find("value.index");
                if(index != 0 && v.number >= 0 && v.number <= 15)
                    index->int32Value = static_cast<int32_t>(v.number);
                break;
            }
            default:
                break;
            }
            if(b.field == "DOL")
                dolApplied = true;
            /* An input record's Soft Channel device may keep its own copy of
             * the value (DevAiSoft); write() brings it up to date, as for a
             * client put, so the device's read() keeps the linked value. */
            if(b.field == "INP" && instance.deviceSupport != 0)
                instance.deviceSupport->write(record, instance.devicePrivate);
        }
        else if(v.isText && b.value != "SELN" && b.value.compare(0, 2, "DO") != 0 &&
                b.value.size() != 1)
            paras::setFieldText(record, b.value, v.text);
        else
            paras::setFieldNumber(record, b.value, v.number);
    }
    /* OMSL closed_loop: the value from DOL is written like a put. */
    if(writeDol && dolApplied && isOutputType(instance.type) && instance.recordSupport != 0)
        instance.recordSupport->write(record, instance.deviceSupport, instance.devicePrivate);
}

/**
 * @brief Maximize-severity links, as EPICS (dbLink.c):
 *   MS   the source's severity, as a LINK alarm
 *   MSI  the same, but only when the source is INVALID
 *   MSS  the source's severity with its status and message
 * A link that cannot be read gives LINK/INVALID. Evaluated at every
 * processing, so the alarm goes down with the source's; the highest
 * severity wins.
 */
void PARASIOC::applyLinkAlarm(PARASRecordInstance& instance, PVRecord& record, const LinkInputs& inputs)
{
    int severity = 0;
    int status = paras::pvaAlarmStatus("LINK");
    std::string message = "LINK";
    for(std::size_t i = 0; i < inputs.size(); ++i)
    {
        const LinkValue& v = inputs[i].second;
        int s = 0;
        bool copy = false;
        if(!v.ok)
            s = 3;                                          // unconnected or unreadable link
        else if(v.msMode == paras::DbLink::MS_MS)
            s = v.severity;
        else if(v.msMode == paras::DbLink::MS_MSI)
            s = v.severity >= 3 ? v.severity : 0;
        else if(v.msMode == paras::DbLink::MS_MSS)
        {
            s = v.severity;
            copy = true;
        }
        if(s > severity)
        {
            severity = s;
            status = copy ? v.status : paras::pvaAlarmStatus("LINK");
            message = copy ? v.message : std::string("LINK");
        }
    }
    /* EPICS resets alarms at every processing; record support here keeps
     * the alarm when it has no limits to evaluate, so an alarm the links
     * raised is still on the record from an earlier processing: replace it
     * by this one's (cleared when the links are fine and the sources no
     * longer alarm). */
    /* Still the links' alarm only if nothing replaced it since (record
     * support may have raised its own, e.g. HIHI). */
    const PVValue::Node* currentMessage = record.value.find("alarm.message");
    const bool ownAlarm = instance.linkAlarmRaised && currentMessage != 0 &&
                          currentMessage->kind == PVValue::Kind::String &&
                          currentMessage->stringValue == instance.linkAlarmMessage;
    if(severity == 0)
    {
        if(ownAlarm)
        {
            record.value.setInt32("alarm.severity", 0);
            record.value.setInt32("alarm.status", 0);
            record.value.setString("alarm.message", "NO_ALARM");
        }
        instance.linkAlarmRaised = false;
        return;
    }
    const PVValue::Node* current = record.value.find("alarm.severity");
    if(!ownAlarm && current != 0 && current->kind == PVValue::Kind::Int32 && current->int32Value >= severity)
        return;                                             // the record's own alarm is as high
    record.value.setInt32("alarm.severity", severity);
    record.value.setInt32("alarm.status", status);
    record.value.setString("alarm.message", message);
    instance.linkAlarmRaised = true;
    instance.linkAlarmMessage = message;
}

// ===========================================================================
// Writing: output and processing links
// ===========================================================================

/**
 * @brief Write `value` to the field of `target` named by an output link; .PROC
 *        only processes it.
 *
 * A PP link processes a passive target.
 *
 * @return false when the write was refused
 */
bool PARASIOC::writeLinkField(PARASRecordInstance& target, const paras::DbLink& link,
                              const LinkValue& value, std::vector<const PARASRecordInstance*>& chain)
{
    if(link.field == "PROC")
    {
        if(!inChain(chain, &target))
            processChain(target, chain);
        return true;
    }

    const bool process = link.pp && isPassive(target) && !inChain(chain, &target);
    if(link.field != "VAL")
    {
        database_.withRecord(target.name, [&](PVRecord& r)
        {
            if(value.isText)
                paras::setFieldText(r, link.field, value.text);
            else
                paras::setFieldNumber(r, link.field, value.number);
        });
        if(process)
            processChain(target, chain);
        return true;
    }

    /* VAL: a value of the target's own kind. */
    PVValue v;
    bool built = false;
    const PVDatabase& db = database_;
    db.withRecord(target.name, [&](const PVRecord& r)
    {
        const PVValue::Node* node = r.value.find("value");
        if(node == 0)
            return;
        switch(node->kind)
        {
        case PVValue::Kind::Float64:
            built = v.setFloat64("value", value.isText ? std::strtod(value.text.c_str(), 0) : value.number);
            break;
        case PVValue::Kind::Int32:
        {
            const double d = value.isText ? std::strtod(value.text.c_str(), 0) : value.number;
            built = v.setInt32("value", std::isfinite(d) ? static_cast<int32_t>(d) : 0);
            break;
        }
        case PVValue::Kind::String:
            built = v.setString("value", value.isText ? value.text : formatNumber(value.number));
            break;
        case PVValue::Kind::Structure:
        {
            int index = static_cast<int>(value.number);
            const PVValue::Node* choices = r.value.find("value.choices");
            if(value.isText && choices != 0 && choices->kind == PVValue::Kind::StringArray)
                for(std::size_t k = 0; k < choices->stringArrayValue.size(); ++k)
                    if(choices->stringArrayValue[k] == value.text)
                        index = static_cast<int>(k);
            built = v.setInt32("value.index", index);
            break;
        }
        default:
            break;
        }
    });
    if(!built)
        return false;
    if(process)
        return putChain(target, v, chain);

    /* NPP: write without processing; monitors see the new value. */
    const TypeDef* type = 0;
    PVValue after;
    uint64_t sequence = 0;
    uint16_t mask = 0;
    database_.withRecord(target.name, [&](PVRecord& r)
    {
        if(!target.monitorState.initialized)
            paras::initMonitorState(target.monitorState, r.value);
        r.value.mergeFrom(v);
        mask = paras::updateMonitorState(target.monitorState, r.value, target.mdel, target.adel);
        if(mask != 0)
        {
            type = &r.type;
            after = r.value;
            sequence = PVDatabase::nextUpdateSequence();
        }
    });
    if(type != 0 && monitorEventPublisher_)
        monitorEventPublisher_(target.name, *type, after, sequence, mask);
    if(mask != 0)
        afterPost(target, mask);
    return true;
}

/**
 * @brief Step 3: after the record processed, write its output links (OUT,
 *        OUTA.., LNK0..).
 *
 * A PP output link processes a passive target. seq records write each link
 * after its delay (DLYn) through the worker.
 */
void PARASIOC::writeOutputs(PARASRecordInstance& instance,
                            std::vector<const PARASRecordInstance*>& chain)
{
    if(instance.outputLinks.empty() && instance.processLinks.empty())
        return;

    /* What this processing selected, read under this record's lock. */
    bool calcoutFires = false;
    std::vector<bool> chosen(16, true);
    double delays[16] = { 0 };
    double odly = 0;
    database_.withRecord(instance.name, [&](PVRecord& r)
    {
        if(instance.type == "calcout")
        {
            calcoutFires = paras::fieldText(r, "__OUT") == "1";
            paras::setFieldText(r, "__OUT", "0");
            odly = paras::fieldNumber(r, "ODLY", 0);
        }
        if(instance.type == "fanout" || instance.type == "dfanout" || instance.type == "seq")
            for(int k = 0; k < 16; ++k)
                chosen[k] = selected(r, k);
        if(instance.type == "seq")
            for(int k = 0; k < 16; ++k)
                delays[k] = paras::fieldNumber(r, std::string("DLY") + kHex[k], 0);
    });

    /* fanout: process the selected LNKn targets (forward-link rule: Passive only). */
    for(std::size_t i = 0; i < instance.processLinks.size(); ++i)
    {
        const Binding& b = instance.processLinks[i];
        if(b.target != 0 && chosen[b.index] && isPassive(*b.target) && !inChain(chain, b.target))
            processChain(*b.target, chain);
    }

    double delaySoFar = 0;
    for(std::size_t i = 0; i < instance.outputLinks.size(); ++i)
    {
        const Binding& b = instance.outputLinks[i];
        if(b.target == 0)
            continue;
        if(instance.type == "calcout" && !calcoutFires)
            continue;
        if((instance.type == "dfanout" || instance.type == "seq") && !chosen[b.index])
            continue;
        LinkValue value;
        if(!readLinkField(instance, b.value, value))
            continue;

        double delay = 0;
        if(instance.type == "seq")
            delay = (delaySoFar += delays[b.index]);
        else if(instance.type == "calcout")
            delay = odly;
        if(delay > 0)
        {
            PARASRecordInstance* target = b.target;
            const paras::DbLink link = b.link;
            queueWork(0, [this, target, link, value]()
            {
                std::vector<const PARASRecordInstance*> later;
                writeLinkField(*target, link, value, later);
            }, static_cast<unsigned>(delay * 1000.0 + 0.5));
            continue;
        }
        writeLinkField(*b.target, b.link, value, chain);
    }
}

// ===========================================================================
// CP links and the IOC worker task
// ===========================================================================

void PARASIOC::afterPost(const PARASRecordInstance& source, uint16_t eventMask)
{
    updateGroups(source, eventMask);   // group PVs (IOC/PARASIOCGroups.cpp)
    notifyCp(source, eventMask);       // CP / CPP links
}

/**
 * @brief CP/CPP: when a record posts a value or alarm event, every record with
 *        a CP input link to it is processed (CPP: only if that record is
 *        Passive).
 *
 * The processing is queued on the worker, not done here, so a chain of CP links
 * cannot grow the stack without limit.
 */
void PARASIOC::notifyCp(const PARASRecordInstance& source, uint16_t eventMask)
{
    if((eventMask & (paras::DBE_VALUE | paras::DBE_ALARM)) == 0)
        return;
    std::map<const PARASRecordInstance*, std::vector<PARASRecordInstance*> >::const_iterator it =
        cpDependents_.find(&source);
    if(it == cpDependents_.end())
        return;
    for(std::size_t i = 0; i < it->second.size(); ++i)
    {
        PARASRecordInstance* dependent = it->second[i];
        /* CPP processes only a Passive dependent. Each CP link of the
         * dependent is checked (the dependent may have several). */
        bool cppOnly = true;
        for(std::size_t k = 0; k < dependent->inputLinks.size(); ++k)
            if(dependent->inputLinks[k].target == &source && dependent->inputLinks[k].link.cp &&
               !dependent->inputLinks[k].link.cpp)
                cppOnly = false;
        if(cppOnly && !isPassive(*dependent))
            continue;
        queueWork(dependent, std::function<void()>(), 0);
    }
}

/**
 * @brief The IOC's worker queue: a record to process, an action to run, or
 *        both, optionally after a delay.
 *
 * A record already queued is not queued twice: one processing answers several
 * events that came close together.
 */
void PARASIOC::queueWork(PARASRecordInstance* process, const std::function<void()>& action,
                         unsigned delayMs)
{
    if(!workerRunning_.load())
    {
        /* Before the IOC starts (or after it stops) nothing is queued; a
         * delayed output runs at once rather than being lost. */
        if(!process && action)
            action();
        return;
    }
    {
        pva::osal::LockGuard lock(*workMutex_);
        if(process != 0 && delayMs == 0)
            for(std::size_t i = 0; i < work_.size(); ++i)
                if(work_[i].process == process && work_[i].remainingMs == 0)
                    return;   // already queued: one processing serves both events
        WorkItem item;
        item.process = process;
        item.action = action;
        item.remainingMs = delayMs;
        work_.push_back(item);
    }
    workWake_->signal();
}

/**
 * @brief The worker task: runs due items in order, and counts down delayed ones
 *        in 10 ms steps.
 */
void PARASIOC::workerLoop()
{
    const unsigned kStepMs = 10;
    while(workerRunning_.load())
    {
        std::vector<WorkItem> due;
        bool delayed = false;
        {
            pva::osal::LockGuard lock(*workMutex_);
            std::deque<WorkItem> keep;
            for(std::size_t i = 0; i < work_.size(); ++i)
            {
                if(work_[i].remainingMs == 0)
                    due.push_back(work_[i]);
                else
                {
                    keep.push_back(work_[i]);
                    delayed = true;
                }
            }
            work_.swap(keep);
        }
        for(std::size_t i = 0; i < due.size() && workerRunning_.load(); ++i)
        {
            if(due[i].process != 0)
                processRecord(*due[i].process);
            else if(due[i].action)
                due[i].action();
        }
        if(!due.empty())
            continue;
        if(!delayed)
        {
            workWake_->wait();
            continue;
        }
        pva::osal::sleepMilliseconds(kStepMs);
        pva::osal::LockGuard lock(*workMutex_);
        for(std::size_t i = 0; i < work_.size(); ++i)
            work_[i].remainingMs = work_[i].remainingMs > kStepMs ? work_[i].remainingMs - kStepMs : 0;
    }
}

/**
 * @brief Start the IOC worker task ("PARASLinks"): CP/CPP link processing and
 *        delayed seq/calcout outputs run there, not in the caller.
 */
bool PARASIOC::startWorker()
{
    if(workerRunning_.load())
        return true;
    if(workMutex_ == 0 || workWake_ == 0)
        return false;
    workerRunning_.store(true);
    worker_ = pva::osal::createTask([this]() { workerLoop(); }, "PARASLinks", 0, pva::osal::kPriorityWorker);
    if(worker_ == 0 || !worker_->start())
    {
        workerRunning_.store(false);
        delete worker_;
        worker_ = 0;
        PVA_LOG(LogLevel::ERROR, "Failed to start the IOC link worker task");
        return false;
    }
    return true;
}

/** @brief Stop and join the worker. */
void PARASIOC::stopWorker()
{
    if(!workerRunning_.load())
        return;
    workerRunning_.store(false);
    workWake_->signal();
    if(worker_ != 0)
    {
        worker_->join();
        delete worker_;
        worker_ = 0;
    }
    pva::osal::LockGuard lock(*workMutex_);
    work_.clear();
}
