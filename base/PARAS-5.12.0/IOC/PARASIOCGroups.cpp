// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PARASIOCGroups.cpp
 * @brief Group PVs: one PVA structure assembled from several records, defined
 *        as EPICS 7 QSRV does, with info(Q:group, {...}) in the member records:
 *
 *   record(ai, "LLRF:CAV1:AMPERR") {
 *       info(Q:group, {
 *           "LLRF:CAV1": {
 *               "+id": "llrf:cavity",          (optional structure ID)
 *               "+atomic": true,               (default true)
 *               "measurement.AMPERR": {
 *                   "+channel": "VAL",          (only VAL is supported)
 *                   "+type": "plain",           (plain | scalar | meta; default scalar)
 *                   "+trigger": "*",            (group fields this member posts)
 *                   "+putorder": 0              (writable through the group, in this order)
 *               }
 *           }
 *       })
 *   }
 *
 * Leaf contents: plain = the record's value; scalar = the record's whole
 * structure (value, alarm, timeStamp, display, ...); meta = alarm and
 * timeStamp only. The group is a PVA record in PVDatabase (CA has no
 * structure form; each member stays its own CA and PVA channel).
 *
 * Every monitor event of a member refreshes its leaf. A member with
 * +trigger also refreshes the leaves it names ("*" = all) and posts one
 * group update. With +atomic those leaves are read with all their records
 * locked together (PVDatabase::withRecords, sorted lock order), so one
 * update is one consistent snapshot.
 *
 * A PVA put to the group writes each member with +putorder whose leaf
 * differs from the group's current value, in +putorder order, through the
 * normal put path (processing, links, events).
 */

#include "PARASIOC.h"

#include "Json.h"
#include "MonitorDeadband.h"
#include "PVDatabase.h"
#include "PVRecord.h"
#include "../PVA/PVALog.h"

#include <algorithm>
#include <cmath>

namespace {

typedef TypeDef::Field Field;

/** @brief Copy `src` (a member record's field) under `parent` as `name`. */
bool copyField(TypeDef& type, Field* parent, const Field& src, const std::string& name)
{
    switch(src.type)
    {
    case Struct:
    {
        Field* s = type.addStruct(parent, name, src.id);
        if(s == 0)
            return false;
        for(std::size_t i = 0; i < src.children.size(); ++i)
            if(!copyField(type, s, *src.children[i], src.children[i]->name))
                return false;
        return true;
    }
    case StructureArray:
    case Union:
    case Variant:
        return false;   // not needed for scalar, enum and array members
    default:
        return type.addField(parent, src.type, name) != 0;
    }
}

/**
 * @brief The structure for `path`'s parent, creating the levels in between.
 */
Field* parentOf(TypeDef& type, const std::string& path, std::string& leaf)
{
    Field* at = type.root();
    std::string::size_type start = 0, dot;
    while((dot = path.find('.', start)) != std::string::npos)
    {
        const std::string seg = path.substr(start, dot - start);
        Field* next = 0;
        for(std::size_t i = 0; i < at->children.size(); ++i)
            if(at->children[i]->name == seg)
                next = at->children[i].get();
        if(next == 0)
            next = type.addStruct(at, seg);
        else if(next->type != Struct)
            return 0;
        at = next;
        start = dot + 1;
    }
    leaf = path.substr(start);
    return at;
}

/**
 * @brief The comma-separated trigger list of a group member (Q:group
 *        "+trigger").
 */
std::vector<std::string> splitTriggers(const std::string& text)
{
    std::vector<std::string> out;
    std::string::size_type start = 0;
    while(start <= text.size())
    {
        std::string::size_type comma = text.find(',', start);
        if(comma == std::string::npos)
            comma = text.size();
        std::string t = text.substr(start, comma - start);
        const std::string::size_type b = t.find_first_not_of(' ');
        const std::string::size_type e = t.find_last_not_of(' ');
        if(b != std::string::npos)
            out.push_back(t.substr(b, e - b + 1));
        start = comma + 1;
    }
    return out;
}

/** @brief What a leaf holds, copied from the member's value tree. */
void copyLeaf(const PARASIOC::GroupMember& m, const PVRecord& member, PVValue& group)
{
    if(m.kind == PARASIOC::GroupMember::PLAIN)
    {
        const PVValue::Node* v = member.value.find("value");
        if(v != 0)
            *group.ensureNode(m.path) = *v;
        return;
    }
    if(m.kind == PARASIOC::GroupMember::SCALAR)
    {
        const PVValue::Node* root = member.value.find("");
        PVValue::Node* leaf = group.ensureNode(m.path);
        if(root != 0)
            *leaf = *root;
        return;
    }
    const char* parts[] = { "alarm", "timeStamp" };
    for(int k = 0; k < 2; ++k)
    {
        const PVValue::Node* n = member.value.find(parts[k]);
        if(n != 0)
            *group.ensureNode(m.path + "." + parts[k]) = *n;
    }
}

/**
 * @brief Whether two value nodes hold the same value (a group update only posts
 *        what changed).
 */
bool nodesEqual(const PVValue::Node& a, const PVValue::Node& b)
{
    if(a.kind != b.kind)
        return false;
    switch(a.kind)
    {
    case PVValue::Kind::Float64: return a.float64Value == b.float64Value ||
                                        (std::isnan(a.float64Value) && std::isnan(b.float64Value));
    case PVValue::Kind::Int32:   return a.int32Value == b.int32Value;
    case PVValue::Kind::Int64:   return a.int64Value == b.int64Value;
    case PVValue::Kind::Bool:    return a.boolValue == b.boolValue;
    case PVValue::Kind::String:  return a.stringValue == b.stringValue;
    case PVValue::Kind::DoubleArray: return a.doubleArrayValue == b.doubleArrayValue;
    case PVValue::Kind::StringArray: return a.stringArrayValue == b.stringArrayValue;
    case PVValue::Kind::Structure:
    {
        if(a.children.size() != b.children.size())
            return false;
        for(std::map<std::string, PVValue::Node>::const_iterator i = a.children.begin(),
            j = b.children.begin(); i != a.children.end(); ++i, ++j)
            if(i->first != j->first || !nodesEqual(i->second, j->second))
                return false;
        return true;
    }
    default:
        return false;
    }
}

} // namespace

// ===========================================================================
// Building the groups (end of loadRecords)
// ===========================================================================

/**
 * @brief Build the group PVs from the records' info(Q:group, {...}) entries, as
 *        QSRV does.
 *
 * @return false on an invalid definition (the error is logged)
 */
bool PARASIOC::buildGroups(const std::vector<DBRecordDef>& defs)
{
    std::map<std::string, GroupPV> found;
    std::vector<std::string> order;   // groups in the order first seen

    for(std::size_t d = 0; d < defs.size(); ++d)
    {
        std::map<std::string, std::string>::const_iterator info = defs[d].info.find("Q:group");
        if(info == defs[d].info.end())
            continue;
        paras::JsonValue json;
        std::string error;
        if(!paras::parseJson(info->second, json, error) || json.type != paras::JsonValue::OBJECT)
        {
            PVA_LOG(LogLevel::ERROR, "Record %s: info(Q:group): %s", defs[d].name.c_str(),
                    error.empty() ? "expected a JSON object" : error.c_str());
            return false;
        }
        for(std::size_t g = 0; g < json.members.size(); ++g)
        {
            const std::string& groupName = json.members[g].first;
            const paras::JsonValue& body = json.members[g].second;
            if(body.type != paras::JsonValue::OBJECT)
            {
                PVA_LOG(LogLevel::ERROR, "Record %s: group %s: expected an object",
                        defs[d].name.c_str(), groupName.c_str());
                return false;
            }
            if(found.find(groupName) == found.end())
            {
                order.push_back(groupName);
                found[groupName].name = groupName;
                found[groupName].atomic = true;
            }
            GroupPV& group = found[groupName];
            for(std::size_t f = 0; f < body.members.size(); ++f)
            {
                const std::string& key = body.members[f].first;
                const paras::JsonValue& v = body.members[f].second;
                if(key == "+id") { group.id = v.text; continue; }
                if(key == "+atomic") { group.atomic = v.type == paras::JsonValue::BOOL ? v.boolean : true; continue; }
                if(!key.empty() && key[0] == '+')
                {
                    PVA_LOG(LogLevel::WARN, "Group %s: option %s is not supported; ignored",
                            groupName.c_str(), key.c_str());
                    continue;
                }
                if(v.type != paras::JsonValue::OBJECT)
                {
                    PVA_LOG(LogLevel::ERROR, "Group %s: field %s: expected an object",
                            groupName.c_str(), key.c_str());
                    return false;
                }
                GroupMember m;
                m.path = key;
                m.record = defs[d].name;
                m.kind = GroupMember::SCALAR;
                m.triggerAll = false;
                m.putOrderSet = false;
                m.putOrder = 0;
                m.instance = 0;
                const paras::JsonValue* channel = v.get("+channel");
                if(channel != 0 && channel->text != "VAL")
                {
                    PVA_LOG(LogLevel::ERROR, "Group %s: field %s: +channel '%s': only VAL is supported",
                            groupName.c_str(), key.c_str(), channel->text.c_str());
                    return false;
                }
                const paras::JsonValue* t = v.get("+type");
                const std::string kind = t ? t->text : "scalar";
                if(kind == "plain") m.kind = GroupMember::PLAIN;
                else if(kind == "scalar") m.kind = GroupMember::SCALAR;
                else if(kind == "meta") m.kind = GroupMember::META;
                else
                {
                    PVA_LOG(LogLevel::ERROR, "Group %s: field %s: +type '%s' is not supported "
                            "(plain, scalar, meta)", groupName.c_str(), key.c_str(), kind.c_str());
                    return false;
                }
                if(const paras::JsonValue* tr = v.get("+trigger"))
                {
                    if(tr->text == "*")
                        m.triggerAll = true;
                    else
                        m.triggers = splitTriggers(tr->text);
                }
                if(const paras::JsonValue* po = v.get("+putorder"))
                {
                    m.putOrderSet = true;
                    m.putOrder = static_cast<int>(po->number);
                }
                for(std::size_t k = 0; k < group.members.size(); ++k)
                    if(group.members[k].path == m.path)
                    {
                        PVA_LOG(LogLevel::ERROR, "Group %s: field %s is defined twice (%s and %s)",
                                groupName.c_str(), key.c_str(), group.members[k].record.c_str(),
                                m.record.c_str());
                        return false;
                    }
                group.members.push_back(m);
            }
        }
    }

    for(std::size_t o = 0; o < order.size(); ++o)
    {
        GroupPV group = found[order[o]];
        if(database_.exists(group.name))
        {
            PVA_LOG(LogLevel::ERROR, "Group %s: a record has the same name", group.name.c_str());
            return false;
        }
        PVRecord record;
        record.name = group.name;
        record.type = TypeDef(Struct, group.id);
        bool ok = true;
        for(std::size_t i = 0; i < group.members.size() && ok; ++i)
        {
            GroupMember& m = group.members[i];
            m.instance = findRecord(m.record);
            if(m.instance == 0)
            {
                ok = false;
                break;
            }
            const TypeDef* memberType = 0;
            database_.withRecord(m.record, [&](const PVRecord& r) { memberType = &r.type; });
            std::string leaf;
            Field* parent = memberType ? parentOf(record.type, m.path, leaf) : 0;
            if(parent == 0)
            {
                PVA_LOG(LogLevel::ERROR, "Group %s: field %s clashes with another field",
                        group.name.c_str(), m.path.c_str());
                return false;
            }
            const Field* src = 0;
            if(m.kind == GroupMember::PLAIN)
                src = memberType->find("value");
            else
                src = memberType->root();
            if(m.kind == GroupMember::META)
            {
                Field* s = record.type.addStruct(parent, leaf);
                const Field* a = memberType->find("alarm");
                const Field* ts = memberType->find("timeStamp");
                ok = s != 0 && a != 0 && ts != 0 && copyField(record.type, s, *a, "alarm") &&
                     copyField(record.type, s, *ts, "timeStamp");
            }
            else
                ok = src != 0 && copyField(record.type, parent, *src, leaf);
            if(!ok)
                PVA_LOG(LogLevel::ERROR, "Group %s: field %s: record %s has no suitable value",
                        group.name.c_str(), m.path.c_str(), m.record.c_str());
        }
        if(!ok)
            return false;
        record.type.assignOffsets();
        for(std::size_t i = 0; i < group.members.size(); ++i)
            database_.withRecord(group.members[i].record, [&](const PVRecord& r)
            {
                copyLeaf(group.members[i], r, record.value);
            });
        if(!database_.add(std::move(record)))
        {
            PVA_LOG(LogLevel::ERROR, "Group %s: could not be added", group.name.c_str());
            return false;
        }
        const std::size_t index = groups_.size();
        groupIndex_[group.name] = index;
        for(std::size_t i = 0; i < group.members.size(); ++i)
            groupMembers_[group.members[i].instance].push_back(std::make_pair(index, i));
        groups_.push_back(group);
        PVA_LOG(LogLevel::INFO, "Group PV %s: %u fields%s", group.name.c_str(),
                static_cast<unsigned>(group.members.size()), group.atomic ? ", atomic" : "");
    }
    return true;
}

// ===========================================================================
// Updates: a member posted an event
// ===========================================================================

/**
 * @brief Recompute group `g` from its members and, when `publish`, post the
 *        update to monitors.
 */
bool PARASIOC::refreshGroup(std::size_t g, const std::vector<std::size_t>& members,
                            bool publish, uint16_t eventMask)
{
    const GroupPV& group = groups_[g];
    PVValue leaves;
    if(group.atomic && members.size() > 1)
    {
        std::vector<std::string> names;
        for(std::size_t i = 0; i < members.size(); ++i)
            names.push_back(group.members[members[i]].record);
        database_.withRecords(names, [&](const std::vector<const PVRecord*>& records)
        {
            for(std::size_t i = 0; i < members.size(); ++i)
                if(records[i] != 0)
                    copyLeaf(group.members[members[i]], *records[i], leaves);
        });
    }
    else
    {
        for(std::size_t i = 0; i < members.size(); ++i)
            database_.withRecord(group.members[members[i]].record, [&](const PVRecord& r)
            {
                copyLeaf(group.members[members[i]], r, leaves);
            });
    }

    const TypeDef* type = 0;
    PVValue snapshot;
    uint64_t sequence = 0;
    database_.withRecord(group.name, [&](PVRecord& r)
    {
        r.value.mergeFrom(leaves);
        if(publish)
        {
            type = &r.type;
            snapshot = r.value;
            sequence = PVDatabase::nextUpdateSequence();
        }
    });
    if(type != 0 && monitorEventPublisher_)
        monitorEventPublisher_(group.name, *type, snapshot, sequence, eventMask);
    return true;
}

/**
 * @brief A member record posted an event: refresh its field in every group it
 *        belongs to and, if its +trigger says so, post the group to its
 *        monitors (the fields named by +trigger, or all with "*").
 */
void PARASIOC::updateGroups(const PARASRecordInstance& source, uint16_t eventMask)
{
    std::map<const PARASRecordInstance*, std::vector<std::pair<std::size_t, std::size_t> > >::const_iterator it =
        groupMembers_.find(&source);
    if(it == groupMembers_.end() || eventMask == 0)
        return;
    for(std::size_t k = 0; k < it->second.size(); ++k)
    {
        const std::size_t g = it->second[k].first;
        const GroupMember& m = groups_[g].members[it->second[k].second];
        std::vector<std::size_t> refresh(1, it->second[k].second);
        const bool triggers = m.triggerAll || !m.triggers.empty();
        if(m.triggerAll)
        {
            refresh.clear();
            for(std::size_t i = 0; i < groups_[g].members.size(); ++i)
                refresh.push_back(i);
        }
        else
            for(std::size_t t = 0; t < m.triggers.size(); ++t)
                for(std::size_t i = 0; i < groups_[g].members.size(); ++i)
                    if(groups_[g].members[i].path == m.triggers[t] &&
                       std::find(refresh.begin(), refresh.end(), i) == refresh.end())
                        refresh.push_back(i);
        refreshGroup(g, refresh, triggers, eventMask);
    }
}

// ===========================================================================
// Puts through the group
// ===========================================================================

/**
 * @brief A put to group `g`: each writable member gets its part of `value`.
 *
 * @return false when a member refused
 */
bool PARASIOC::putGroup(std::size_t g, const PVValue& value)
{
    const GroupPV& group = groups_[g];
    PVValue current;
    database_.withRecord(group.name, [&](const PVRecord& r) { current = r.value; });

    std::vector<const GroupMember*> writable;
    for(std::size_t i = 0; i < group.members.size(); ++i)
        if(group.members[i].putOrderSet && group.members[i].kind != GroupMember::META)
            writable.push_back(&group.members[i]);
    std::stable_sort(writable.begin(), writable.end(),
                     [](const GroupMember* a, const GroupMember* b) { return a->putOrder < b->putOrder; });

    bool ok = true;
    std::vector<const PARASRecordInstance*> chain;
    for(std::size_t i = 0; i < writable.size(); ++i)
    {
        const GroupMember& m = *writable[i];
        const std::string leaf = m.kind == GroupMember::PLAIN ? m.path : m.path + ".value";
        const PVValue::Node* incoming = value.find(leaf);
        const PVValue::Node* now = current.find(leaf);
        if(incoming == 0 || (now != 0 && nodesEqual(*incoming, *now)))
            continue;   // this leaf was not written
        PVValue put;
        *put.ensureNode("value") = *incoming;
        ok = putChain(*m.instance, put, chain) && ok;
    }
    return ok;
}
