// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ArchiveRuns.cpp
 * @brief PARAS archive runs.
 *
 * See ArchiveRuns.h.
 */
#include "ArchiveRuns.h"
#include "DBJson.h"
#include "Json.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

namespace paras {
namespace archiver {

namespace {

/**
 * @brief True for a run name: 1-128 letters, digits, . _ - and not starting
 *        with a dot.
 */
bool validName(const std::string& n)
{
    if(n.empty() || n.size() > 128 || n[0] == '.')
        return false;
    for(std::size_t i = 0; i < n.size(); ++i)
        if(!(std::isalnum(static_cast<unsigned char>(n[i])) || n[i] == '_' || n[i] == '-' || n[i] == '.'))
            return false;
    return true;
}

/** @brief True when `path` exists. */
bool exists(const std::string& path)
{
    struct stat st;
    return ::stat(path.c_str(), &st) == 0;
}

/** @brief Files (relative) and their total size under dir. */
void walk(const std::string& dir, const std::string& rel, std::vector<std::string>& files, uint64_t& bytes)
{
    DIR* d = ::opendir(dir.c_str());
    if(d == 0)
        return;
    while(dirent* e = ::readdir(d))
    {
        const std::string n = e->d_name;
        if(n == "." || n == "..")
            continue;
        const std::string path = dir + "/" + n;
        struct stat st;
        if(::stat(path.c_str(), &st) != 0)
            continue;
        if(S_ISDIR(st.st_mode))
            walk(path, rel.empty() ? n : rel + "/" + n, files, bytes);
        else
        {
            files.push_back(rel.empty() ? n : rel + "/" + n);
            bytes += static_cast<uint64_t>(st.st_size);
        }
    }
    ::closedir(d);
    std::sort(files.begin(), files.end());
}

/**
 * @brief Write `text` to `path` through a temporary file and rename.
 *
 * @return false with `error`
 */
bool writeText(const std::string& path, const std::string& text, std::string& error)
{
    const std::string tmp = path + ".tmp";
    std::ofstream out(tmp.c_str());
    out << text;
    out.close();
    if(!out || std::rename(tmp.c_str(), path.c_str()) != 0)
    {
        error = "cannot write " + path + ": " + std::strerror(errno);
        return false;
    }
    return true;
}

/** @brief The string `k` of `o`, or "". */
std::string text(const JsonValue& o, const char* k)
{
    const JsonValue* v = o.get(k);
    return v != 0 && v->type == JsonValue::STRING ? v->text : std::string();
}

/** @brief The number `k` of `o`, or 0. */
double number(const JsonValue& o, const char* k)
{
    const JsonValue* v = o.get(k);
    return v != 0 && v->type == JsonValue::NUMBER ? v->number : 0;
}

} // namespace

std::string runsDirectory(const StorageConfig& s)
{
    if(!s.runsDirectory.empty())
        return s.runsDirectory;
    if(s.type == "chunks" && !s.stages.empty())
        return s.stages.back().directory + "/runs";
    if(s.type == "chunks")
        return s.directory + "/runs";
    return "runs";
}

/**
 * @brief A "run" is a time window of selected PVs copied out of the archive
 *        into a directory of its own (with a manifest), so an experiment's data
 *        stays together and is kept when the archive's retention deletes old
 *        data.
 */
bool saveRun(db::IArchiveStore& source, const std::string& runsDir, const RunRequest& r, RunInfo& info,
             std::string& error, void (*progress)(const std::string&, uint64_t))
{
    if(!validName(r.name))
    {
        error = "run name must be letters, digits, '.', '_' or '-' (not starting with '.')";
        return false;
    }
    if(r.pvs.empty() || r.end < r.start)
    {
        error = "a run needs PVs and an end not before its start";
        return false;
    }
    const std::string dir = r.directory.empty() ? runsDir + "/" + r.name : r.directory;
    if(exists(dir + "/run.json") || exists(runsDir + "/" + r.name + ".json"))
    {
        error = "run " + r.name + " exists already (runs are not replaced)";
        return false;
    }
    db::StoreConfig target;
    target.type = "chunks";
    db::StageConfig stage;
    stage.name = "run";
    stage.directory = dir;
    stage.partition = "none";
    target.stages.push_back(stage);
    target.catalog = dir + "/catalog";
    target.fsync = true;
    std::unique_ptr<db::IArchiveStore> out = db::createStore(target, error);
    if(!out)
        return false;
    info = RunInfo();
    std::string pvJson;
    for(std::size_t i = 0; i < r.pvs.size(); ++i)
    {
        db::HistoryQuery q;
        q.pv = r.pvs[i];
        q.start = r.start;
        q.end = r.end;
        q.limit = 2000;                       // pages: bounded memory for any window
        uint64_t events = 0;
        while(true)
        {
            std::vector<db::Sample> page;
            if(!source.history(q, page, error))
                return false;
            if(page.empty())
                break;
            if(!out->write(page, error))
                return false;
            events += page.size();
            if(page.size() < q.limit)
                break;
            q.start = page.back().time + 1;
        }
        info.events += events;
        if(progress)
            progress(r.pvs[i], events);
        pvJson += (i ? "," : "");
        db::jsonQuote(pvJson, r.pvs[i]);
        pvJson += ":{\"events\":" + std::to_string(events) + "}";
    }
    out.reset();
    for(std::size_t at = dir.find('/', 1); ; at = dir.find('/', at + 1))
    {
        ::mkdir(dir.substr(0, at).c_str(), 0775);       // an empty run still gets its directory
        if(at == std::string::npos)
            break;
    }
    std::vector<std::string> files;
    uint64_t bytes = 0;
    walk(dir + "/pv", "pv", files, bytes);
    info.name = r.name;
    info.comment = r.comment;
    info.author = r.author;
    info.directory = dir;
    info.created = db::formatTime(db::nowNs());
    info.start = db::formatTime(r.start);
    info.end = db::formatTime(r.end);
    info.pvs = r.pvs.size();
    info.bytes = bytes;
    std::string m = "{\"name\":";
    db::jsonQuote(m, r.name);
    m += ",\"comment\":";
    db::jsonQuote(m, r.comment);
    m += ",\"author\":";
    db::jsonQuote(m, r.author);
    m += ",\"created\":\"" + info.created + "\",\"start\":\"" + info.start + "\",\"end\":\"" + info.end +
         "\",\"start_ns\":" + std::to_string(r.start) + ",\"end_ns\":" + std::to_string(r.end) + ",\"source\":";
    db::jsonQuote(m, source.describe());
    m += ",\"directory\":";
    db::jsonQuote(m, dir);
    m += ",\"format\":\"paras-chunks-1\",\"events\":" + std::to_string(info.events) + ",\"bytes\":" +
         std::to_string(bytes) + ",\"pvs\":{" + pvJson + "},\"files\":[";
    for(std::size_t i = 0; i < files.size(); ++i)
    {
        if(i)
            m += ',';
        db::jsonQuote(m, files[i]);
    }
    m += "]}\n";
    if(!writeText(dir + "/run.json", m, error))
        return false;
    if(dir != runsDir + "/" + r.name)
    {
        /* Recorded in the runs directory too, so `run list` finds it. */
        std::string partial = runsDir[0] == '/' ? "/" : "";
        std::stringstream in(runsDir);
        std::string part;
        while(std::getline(in, part, '/'))
        {
            if(part.empty())
                continue;
            partial += part;
            if(::mkdir(partial.c_str(), 0775) != 0 && errno != EEXIST)
            {
                error = "cannot create " + partial + ": " + std::strerror(errno);
                return false;
            }
            partial += '/';
        }
        if(!writeText(runsDir + "/" + r.name + ".json", m, error))
            return false;
    }
    return true;
}

/**
 * @brief The runs in `runsDir`, from their run.json files.
 *
 * @return false with `error`
 */
bool listRuns(const std::string& runsDir, std::vector<RunInfo>& runs, std::string& error)
{
    runs.clear();
    DIR* d = ::opendir(runsDir.c_str());
    if(d == 0)
        return true;
    std::vector<std::string> manifests;
    while(dirent* e = ::readdir(d))
    {
        const std::string n = e->d_name;
        if(n[0] == '.')
            continue;
        if(n.size() > 5 && n.compare(n.size() - 5, 5, ".json") == 0)
            manifests.push_back(runsDir + "/" + n);
        else if(exists(runsDir + "/" + n + "/run.json"))
            manifests.push_back(runsDir + "/" + n + "/run.json");
    }
    ::closedir(d);
    for(std::size_t i = 0; i < manifests.size(); ++i)
    {
        std::ifstream in(manifests[i].c_str());
        std::stringstream s;
        s << in.rdbuf();
        JsonValue root;
        std::string err;
        if(!parseJson(s.str(), root, err) || root.type != JsonValue::OBJECT)
            continue;
        RunInfo r;
        r.name = text(root, "name");
        r.comment = text(root, "comment");
        r.author = text(root, "author");
        r.directory = text(root, "directory");
        r.created = text(root, "created");
        r.start = text(root, "start");
        r.end = text(root, "end");
        r.events = static_cast<uint64_t>(number(root, "events"));
        r.bytes = static_cast<uint64_t>(number(root, "bytes"));
        if(const JsonValue* p = root.get("pvs"))
            r.pvs = p->members.size();
        runs.push_back(r);
    }
    std::sort(runs.begin(), runs.end(), [](const RunInfo& a, const RunInfo& b) { return a.created > b.created; });
    (void)error;
    return true;
}

bool loadRunManifest(const std::string& runsDir, const std::string& name, std::string& json, std::string& error)
{
    if(!validName(name))
    {
        error = "invalid run name";
        return false;
    }
    const std::string a = runsDir + "/" + name + "/run.json", b = runsDir + "/" + name + ".json";
    std::ifstream in((exists(a) ? a : b).c_str());
    if(!in)
    {
        error = "no run \"" + name + "\" in " + runsDir;
        return false;
    }
    std::stringstream s;
    s << in.rdbuf();
    json = s.str();
    return true;
}

} // namespace archiver
} // namespace paras
