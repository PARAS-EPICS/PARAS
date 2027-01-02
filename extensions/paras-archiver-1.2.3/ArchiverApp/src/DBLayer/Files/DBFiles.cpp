// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DBFiles.cpp
 * @brief DBLayer backend "files": daily JSON-lines files, no database.
 *
 *   \<directory>/\<YYYY-MM-DD>.jsonl     archive documents, one per line (UTC day written)
 *   \<directory>/snapshots/\<id>.json    MASAR snapshots
 *
 * Writing is exactly what the archiver's file storage always did. Reading
 * scans the files, so it suits tests, commissioning and small sites; use a
 * database for a long-running archive.
 */
#include "DBLayer.h"
#include "DBJson.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fstream>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace paras {
namespace db {

namespace {

bool makeDirectories(const std::string& path, std::string& error)
{
    if(path.empty())
        return true;
    std::string partial = path[0] == '/' ? "/" : "";
    std::stringstream in(path);
    std::string part;
    while(std::getline(in, part, '/'))
    {
        if(part.empty())
            continue;
        partial += part;
        if(::mkdir(partial.c_str(), 0775) != 0 && errno != EEXIST)
        {
            error = "cannot create directory " + partial + ": " + std::strerror(errno);
            return false;
        }
        partial += '/';
    }
    return true;
}

/**
 * @brief Write or append `text` to `path`.
 *
 * @return false with `error`
 */
bool writeFile(const std::string& path, const std::string& text, bool append, std::string& error)
{
    FILE* f = std::fopen(path.c_str(), append ? "a" : "w");
    if(f == 0)
    {
        error = "cannot open " + path + ": " + std::strerror(errno);
        return false;
    }
    bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    ok = std::fflush(f) == 0 && ok;
    ok = ::fsync(::fileno(f)) == 0 && ok;
    ok = std::fclose(f) == 0 && ok;
    if(!ok)
        error = "cannot write " + path + ": " + std::strerror(errno);
    return ok;
}

/** @brief The files in `directory` ending in `suffix`, sorted. */
std::vector<std::string> listFiles(const std::string& directory, const std::string& suffix)
{
    std::vector<std::string> out;
    DIR* d = ::opendir(directory.c_str());
    if(d == 0)
        return out;
    while(dirent* e = ::readdir(d))
    {
        const std::string n = e->d_name;
        if(n.size() > suffix.size() && n.compare(n.size() - suffix.size(), suffix.size(), suffix) == 0 && n[0] != '.')
            out.push_back(n);
    }
    ::closedir(d);
    std::sort(out.begin(), out.end());
    return out;
}

/** @brief Time order. */
bool sampleOrder(const Sample& a, const Sample& b)
{
    return a.time < b.time;
}

/**
 * @brief The simplest store: one JSON-lines file per UTC day, each line one
 *        archive document.
 *
 * No database needed; good for tests and small sites, and the files can be
 * imported into MongoDB later.
 */
class FileStore : public IArchiveStore
{
public:
    /** @brief A files store in `c.directory`. */
    explicit FileStore(const StoreConfig& c) : directory_(c.directory) {}

    std::string describe() const override { return "files in " + directory_; }

    bool write(const std::vector<Sample>& batch, std::string& error) override
    {
        std::vector<std::string> docs;
        docs.reserve(batch.size());
        for(std::size_t i = 0; i < batch.size(); ++i)
            docs.push_back(encodeDocument(batch[i]));
        return writeDocuments(docs, error);
    }

    /** @brief The documents as they are: the archiver's own format. */
    bool writeDocuments(const std::vector<std::string>& documents, std::string& error) override
    {
        if(!makeDirectories(directory_, error))
            return false;
        const std::time_t now = std::time(0);
        std::tm utc;
        ::gmtime_r(&now, &utc);
        char name[32];
        std::strftime(name, sizeof name, "%Y-%m-%d.jsonl", &utc);
        std::string text;
        for(std::size_t i = 0; i < documents.size(); ++i)
        {
            text += documents[i];
            text += '\n';
        }
        return writeFile(directory_ + "/" + name, text, true, error);
    }

    bool listPVs(std::vector<std::string>& pvs, std::string& error) override
    {
        std::set<std::string> names;
        scan(std::string(), [&names](const Sample& s) { names.insert(s.pv); });
        pvs.assign(names.begin(), names.end());
        (void)error;
        return true;
    }

    bool history(const HistoryQuery& q, std::vector<Sample>& out, std::string& error) override
    {
        out.clear();
        scan(q.pv, [&](const Sample& s) {
            if(s.pv == q.pv && s.time >= q.start && s.time <= q.end && (!q.valuesOnly || s.isValue()))
                out.push_back(s);
        });
        std::stable_sort(out.begin(), out.end(), sampleOrder);
        removeDuplicates(out);
        if(q.limit > 0 && out.size() > q.limit)
            out.resize(q.limit);
        (void)error;
        return true;
    }

    bool latest(const std::string& pv, TimeNs at, Sample& out, bool& found, std::string& error) override
    {
        found = false;
        scan(pv, [&](const Sample& s) {
            if(s.pv == pv && s.isValue() && s.time <= at && (!found || s.time >= out.time))
            {
                out = s;
                found = true;
            }
        });
        (void)error;
        return true;
    }

    bool saveSnapshot(const Snapshot& snapIn, std::string& id, std::string& error) override
    {
        Snapshot snap = snapIn;
        if(snap.info.id.empty())
            snap.info.id = newSnapshotId(snap.info.created);
        if(snap.info.id.find('/') != std::string::npos || snap.info.id[0] == '.')
        {
            error = "snapshot id must not contain '/' or start with '.'";
            return false;
        }
        const std::string dir = directory_ + "/snapshots";
        if(!makeDirectories(dir, error))
            return false;
        const std::string path = dir + "/" + snap.info.id + ".json";
        if(::access(path.c_str(), F_OK) == 0)
        {
            error = "snapshot " + snap.info.id + " exists already (snapshots are not replaced)";
            return false;
        }
        if(!writeFile(path + ".tmp", encodeSnapshot(snap) + "\n", false, error))
            return false;
        if(std::rename((path + ".tmp").c_str(), path.c_str()) != 0)
        {
            error = "cannot rename " + path + ".tmp: " + std::strerror(errno);
            return false;
        }
        id = snap.info.id;
        return true;
    }

    bool listSnapshots(const std::string& name, std::vector<SnapshotInfo>& out, std::string& error) override
    {
        out.clear();
        const std::string dir = directory_ + "/snapshots";
        const std::vector<std::string> files = listFiles(dir, ".json");
        for(std::size_t i = 0; i < files.size(); ++i)
        {
            Snapshot snap;
            std::string text, err;
            if(!readFile(dir + "/" + files[i], text) || !decodeSnapshot(text, snap, err))
                continue;
            if(name.empty() || snap.info.name == name)
                out.push_back(snap.info);
        }
        std::sort(out.begin(), out.end(),
                  [](const SnapshotInfo& a, const SnapshotInfo& b) { return a.created > b.created; });
        (void)error;
        return true;
    }

    bool loadSnapshot(const std::string& id, Snapshot& out, bool& found, std::string& error) override
    {
        found = false;
        if(id.empty() || id.find('/') != std::string::npos || id[0] == '.')
            return true;
        std::string text;
        if(!readFile(directory_ + "/snapshots/" + id + ".json", text))
            return true;
        if(!decodeSnapshot(text, out, error))
            return false;
        found = true;
        return true;
    }

private:
    /**
     * @brief A whole file into `text`.
     *
     * @return false when it cannot be read
     */
    static bool readFile(const std::string& path, std::string& text)
    {
        std::ifstream in(path.c_str());
        if(!in)
            return false;
        std::stringstream s;
        s << in.rdbuf();
        text = s.str();
        return true;
    }

    /* Every document of every day file; `pv` (if given) pre-filters lines
     * cheaply before they are decoded. */
    /**
     * @brief Queries read the daily files line by line and keep the matching
     *        PV: fine for small archives, slow for large ones (use a database
     *        then).
     */
    template<class F> void scan(const std::string& pv, F f)
    {
        std::string needle;
        if(!pv.empty())
        {
            needle = "\"pv\":";
            jsonQuote(needle, pv);
        }
        const std::vector<std::string> files = listFiles(directory_, ".jsonl");
        for(std::size_t i = 0; i < files.size(); ++i)
        {
            std::ifstream in((directory_ + "/" + files[i]).c_str());
            std::string line;
            while(std::getline(in, line))
            {
                if(line.empty() || (!needle.empty() && line.find(needle) == std::string::npos))
                    continue;
                Sample s;
                std::string err;
                if(decodeDocument(line, s, err))
                    f(s);
            }
        }
    }

    std::string directory_;
};

} // namespace

std::unique_ptr<IArchiveStore> createFileStore(const StoreConfig& config, std::string& error)
{
    if(config.directory.empty())
    {
        error = "files: storage.directory is empty";
        return std::unique_ptr<IArchiveStore>();
    }
    return std::unique_ptr<IArchiveStore>(new FileStore(config));
}

} // namespace db
} // namespace paras
