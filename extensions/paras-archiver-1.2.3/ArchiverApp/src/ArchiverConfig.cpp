// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ArchiverConfig.cpp
 * @brief PARAS archiver configuration file (JSON): parseConfig() and
 *        loadConfig().
 *
 * Kept apart from the archiver itself so tools that only read the archive
 * (paras-archive, paras-archive-service) link without the client library.
 */
#include "Archiver.h"
#include "Json.h"

#include <cmath>
#include <fstream>
#include <set>
#include <sstream>

namespace paras {
namespace archiver {

namespace {

/**
 * @brief Helpers for optional keys: a key that is absent leaves `out` at its
 *        default; a key with the wrong type is an error naming where it is.
 */
bool readText(const JsonValue& o, const char* key, std::string& out, std::string& error, const std::string& where)
{
    const JsonValue* v = o.get(key);
    if(v == 0)
        return true;
    if(v->type != JsonValue::STRING)
    {
        error = where + "." + key + " must be text";
        return false;
    }
    out = v->text;
    return true;
}

/**
 * @brief The number `key` of object `o`, if present.
 *
 * @return false with `error` (at `where`) when it is not a number
 */
bool readNumber(const JsonValue& o, const char* key, double& out, std::string& error, const std::string& where)
{
    const JsonValue* v = o.get(key);
    if(v == 0)
        return true;
    if(v->type != JsonValue::NUMBER || !std::isfinite(v->number))
    {
        error = where + "." + key + " must be a number";
        return false;
    }
    out = v->number;
    return true;
}

/**
 * @brief The flag `key` of object `o`, if present.
 *
 * @return false with `error` when it is not true/false
 */
bool readFlag(const JsonValue& o, const char* key, bool& out, std::string& error, const std::string& where)
{
    const JsonValue* v = o.get(key);
    if(v == 0)
        return true;
    if(v->type != JsonValue::BOOL)
    {
        error = where + "." + key + " must be true or false";
        return false;
    }
    out = v->boolean;
    return true;
}


/**
 * @brief Optional "masar" section: the MASAR / retrieval service.
 *   "masar": {"service": "PARAS:ARCHIVE",
 *             "groups": {"RFQ": ["RFQ:LLRF:AMP", "RFQ:LLRF:PHASE"], ...}}
 * Without groups, the archived PVs form the group "all".
 */
bool readMasar(const JsonValue& root, Config& config, std::string& error)
{
    const JsonValue* m = root.get("masar");
    if(m == 0)
        return true;
    if(m->type != JsonValue::OBJECT)
    {
        error = "masar must be an object";
        return false;
    }
    if(!readText(*m, "service", config.masarService, error, "masar"))
        return false;
    if(config.masarService.empty())
    {
        error = "masar.service must not be empty";
        return false;
    }
    if(const JsonValue* g = m->get("groups"))
    {
        if(g->type != JsonValue::OBJECT)
        {
            error = "masar.groups must be an object of PV lists";
            return false;
        }
        for(std::size_t i = 0; i < g->members.size(); ++i)
        {
            /* A group is a list of PVs, or {"system", "description", "pvs": [...]}. */
            const JsonValue* listPtr = &g->members[i].second;
            const std::string where = "masar.groups." + g->members[i].first;
            std::string system, description;
            if(listPtr->type == JsonValue::OBJECT)
            {
                if(!readText(*listPtr, "system", system, error, where) ||
                   !readText(*listPtr, "description", description, error, where))
                    return false;
                listPtr = listPtr->get("pvs");
                if(listPtr == 0)
                {
                    error = where + ".pvs is required";
                    return false;
                }
            }
            const JsonValue& list = *listPtr;
            if(list.type != JsonValue::ARRAY || list.items.empty())
            {
                error = where + " must be a non-empty list of PV names";
                return false;
            }
            std::vector<std::string> names;
            for(std::size_t k = 0; k < list.items.size(); ++k)
            {
                if(list.items[k].type != JsonValue::STRING || list.items[k].text.empty())
                {
                    error = where + "[" + std::to_string(k) + "] must be a PV name";
                    return false;
                }
                names.push_back(list.items[k].text);
            }
            config.groupInfo[g->members[i].first] = std::make_pair(system, description);
            config.groups[g->members[i].first] = names;
        }
    }
    return true;
}

} // namespace


/**
 * @brief Reads the JSON configuration into Config, section by section (top
 *        level, "storage", "pvs", "masar"), checking every value's type and
 *        range.
 *
 * The archiver refuses to start on the first problem, with a message.
 */
bool parseConfig(const std::string& text, Config& config, std::string& error)
{
    JsonValue root;
    if(!parseJson(text, root, error))
    {
        error = "not valid JSON: " + error;
        return false;
    }
    if(root.type != JsonValue::OBJECT)
    {
        error = "the configuration must be a JSON object";
        return false;
    }
    config = Config();
    if(!readText(root, "name", config.name, error, "config") ||
       !readText(root, "default_protocol", config.defaultProtocol, error, "config") ||
       !readNumber(root, "default_queue_size", config.defaultQueueSize, error, "config"))
        return false;
    if(config.defaultQueueSize < 0 || config.defaultQueueSize > 1000 ||
       config.defaultQueueSize != std::floor(config.defaultQueueSize))
    {
        error = "default_queue_size must be a whole number 0..1000 (0: the server's default)";
        return false;
    }
    if(config.defaultProtocol != "ca" && config.defaultProtocol != "pva")
    {
        error = "default_protocol must be \"ca\" or \"pva\"";
        return false;
    }

    if(const JsonValue* st = root.get("storage"))
    {
        if(st->type != JsonValue::OBJECT)
        {
            error = "storage must be an object";
            return false;
        }
        StorageConfig& s = config.storage;
        double batch = static_cast<double>(s.batchSize), queue = static_cast<double>(s.maxQueue);
        std::string table;
        if(!readText(*st, "type", s.type, error, "storage") || !readText(*st, "uri", s.uri, error, "storage") ||
           !readText(*st, "password", s.password, error, "storage") ||
           !readText(*st, "waveform_file", s.waveformFile, error, "storage") ||
           !readText(*st, "database", s.database, error, "storage") ||
           !readText(*st, "collection", s.collection, error, "storage") ||
           !readText(*st, "table", table, error, "storage") ||
           !readText(*st, "prefix", s.prefix, error, "storage") ||
           !readText(*st, "metadata", s.metadata, error, "storage") ||
           !readText(*st, "directory", s.directory, error, "storage") ||
           !readText(*st, "spool_directory", s.spoolDirectory, error, "storage") ||
           !readNumber(*st, "max_spool_mb", s.maxSpoolMegabytes, error, "storage") ||
           !readNumber(*st, "batch_size", batch, error, "storage") ||
           !readNumber(*st, "flush_seconds", s.flushSeconds, error, "storage") ||
           !readNumber(*st, "max_queue", queue, error, "storage") ||
           !readNumber(*st, "timeout_seconds", s.timeoutSeconds, error, "storage") ||
           !readNumber(*st, "max_length", s.maxLength, error, "storage") ||
           !readFlag(*st, "timescale", s.timescale, error, "storage") ||
           !readText(*st, "catalog", s.catalog, error, "storage") ||
           !readText(*st, "runs_directory", s.runsDirectory, error, "storage") ||
           !readNumber(*st, "move_grace_seconds", s.moveGraceSeconds, error, "storage") ||
           !readFlag(*st, "fsync", s.fsync, error, "storage") ||
           !readFlag(*st, "waveform_references", s.waveformReferences, error, "storage"))
            return false;
        if(!table.empty())
            s.collection = table;
        if(const JsonValue* stages = st->get("stages"))
        {
            if(stages->type != JsonValue::ARRAY || stages->items.empty())
            {
                error = "storage.stages must be a non-empty list of {name, directory, partition, retention_days}";
                return false;
            }
            for(std::size_t i = 0; i < stages->items.size(); ++i)
            {
                const JsonValue& item = stages->items[i];
                const std::string where = "storage.stages[" + std::to_string(i) + "]";
                if(item.type != JsonValue::OBJECT)
                {
                    error = where + " must be an object";
                    return false;
                }
                db::StageConfig stage;
                if(!readText(item, "name", stage.name, error, where.c_str()) ||
                   !readText(item, "directory", stage.directory, error, where.c_str()) ||
                   !readText(item, "partition", stage.partition, error, where.c_str()) ||
                   !readNumber(item, "retention_days", stage.retentionDays, error, where.c_str()))
                    return false;
                if(stage.directory.empty())
                {
                    error = where + ".directory is required";
                    return false;
                }
                if(stage.partition != "hour" && stage.partition != "day" && stage.partition != "month" &&
                   stage.partition != "none")
                {
                    error = where + ".partition must be \"hour\", \"day\", \"month\" or \"none\"";
                    return false;
                }
                if(stage.retentionDays < 0)
                {
                    error = where + ".retention_days must not be negative";
                    return false;
                }
                s.stages.push_back(stage);
            }
        }
        if(s.type == "postgres")
            s.type = "postgresql";
        if(s.metadata == "postgres")
            s.metadata = "postgresql";
        if(s.type != "mongodb" && s.type != "files" && s.type != "hybrid" && s.type != "postgresql" && s.type != "redis" &&
           s.type != "chunks")
        {
            error = "storage.type must be \"files\", \"chunks\", \"postgresql\", \"redis\", \"mongodb\" or \"hybrid\"";
            return false;
        }
        if(s.metadata != "mongodb" && s.metadata != "files" && s.metadata != "postgresql" && s.metadata != "redis")
        {
            error = "storage.metadata must be \"mongodb\", \"postgresql\", \"redis\" or \"files\"";
            return false;
        }
        if(batch < 1 || queue < 1 || s.flushSeconds <= 0 || s.maxSpoolMegabytes <= 0)
        {
            error = "storage.batch_size, max_queue, flush_seconds and max_spool_mb must be positive";
            return false;
        }
        if(s.moveGraceSeconds < 0)
        {
            error = "storage.move_grace_seconds must not be negative";
            return false;
        }
        if(s.timeoutSeconds <= 0 || s.maxLength < 0)
        {
            error = "storage.timeout_seconds must be positive and max_length not negative";
            return false;
        }
        s.batchSize = static_cast<std::size_t>(batch);
        s.maxQueue = static_cast<std::size_t>(queue);
    }

    if(!readMasar(root, config, error))
        return false;

    const JsonValue* pvs = root.get("pvs");
    if(pvs == 0 || pvs->type != JsonValue::ARRAY || pvs->items.empty())
    {
        error = "pvs must be a non-empty list";
        return false;
    }
    std::set<std::string> seen;
    for(std::size_t i = 0; i < pvs->items.size(); ++i)
    {
        const JsonValue& item = pvs->items[i];
        const std::string where = "pvs[" + std::to_string(i) + "]";
        PVConfig pv;
        if(item.type == JsonValue::STRING)
            pv.name = item.text;
        else if(item.type == JsonValue::OBJECT)
        {
            if(!readText(item, "name", pv.name, error, where) || !readText(item, "protocol", pv.protocol, error, where) ||
               !readText(item, "mode", pv.mode, error, where) || !readNumber(item, "period", pv.period, error, where) ||
               !readNumber(item, "deadband", pv.deadband, error, where) || !readText(item, "store", pv.store, error, where) ||
               !readNumber(item, "queue_size", pv.queueSize, error, where))
                return false;
            if(item.get("queue_size") != 0 &&
               (pv.queueSize < 0 || pv.queueSize > 1000 || pv.queueSize != std::floor(pv.queueSize)))
            {
                error = where + ".queue_size must be a whole number 0..1000 (0: the server's default)";
                return false;
            }
        }
        else
        {
            error = where + " must be a name or an object";
            return false;
        }
        if(pv.protocol.empty())
            pv.protocol = config.defaultProtocol;
        if(pv.queueSize < 0)
            pv.queueSize = config.defaultQueueSize;
        if(pv.name.empty())
        {
            error = where + ".name is missing";
            return false;
        }
        if(pv.protocol != "ca" && pv.protocol != "pva")
        {
            error = where + " (" + pv.name + "): protocol must be \"ca\" or \"pva\"";
            return false;
        }
        if(pv.mode != "monitor" && pv.mode != "scan" && pv.mode != "both")
        {
            error = where + " (" + pv.name + "): mode must be \"monitor\", \"scan\" or \"both\"";
            return false;
        }
        if((pv.mode == "scan" || pv.mode == "both") && pv.period < 0.01)
        {
            error = where + " (" + pv.name + "): period must be at least 0.01 s";
            return false;
        }
        if(pv.deadband < 0)
        {
            error = where + " (" + pv.name + "): deadband must not be negative";
            return false;
        }
        if(pv.store != "auto" && pv.store != "value" && pv.store != "structure")
        {
            error = where + " (" + pv.name + "): store must be \"auto\", \"value\" or \"structure\"";
            return false;
        }
        const std::string key = pv.protocol + "://" + pv.name;
        if(!seen.insert(key).second)
        {
            error = where + ": " + key + " is listed twice";
            return false;
        }
        config.pvs.push_back(pv);
    }
    if(config.groups.empty())
    {
        std::vector<std::string>& all = config.groups["all"];
        for(std::size_t i = 0; i < config.pvs.size(); ++i)
            all.push_back(config.pvs[i].name);
    }
    return true;
}

bool loadConfig(const std::string& path, Config& config, std::string& error)
{
    std::ifstream in(path.c_str());
    if(!in)
    {
        error = "cannot read " + path;
        return false;
    }
    std::stringstream text;
    text << in.rdbuf();
    if(!parseConfig(text.str(), config, error))
    {
        error = path + ": " + error;
        return false;
    }
    return true;
}

} // namespace archiver
} // namespace paras
