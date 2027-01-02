// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DBChunks.cpp
 * @brief DBLayer backend "chunks": binary chunk files per PV and time
 *        partition, in storage stages, for full-rate waveforms (the EPICS
 *        Archiver Appliance's short/medium/long-term stores, with PARAS's own
 *        simple file format).
 *
 *   \<stage>/pv/\<PV>/info.json                       pv, protocol, archiver, type
 *   \<stage>/pv/\<PV>/\<part>.\<etype>x\<n>.dat           waveforms: N records of n elements, raw
 *                                                    little-endian \<etype> (f32, f64, i16, ...)
 *   \<stage>/pv/\<PV>/\<part>.\<etype>x\<n>.idx           one 16-byte record per waveform:
 *                                                    int64 t_ns, uint32 count, int8 severity
 *                                                    (-1: none), uint8 status, uint8 flags, uint8 0
 *   \<stage>/pv/\<PV>/\<part>.\<etype>x\<n>.msg.jsonl     alarm messages of alarmed rows {"t":ns,"m":".."}
 *   \<stage>/pv/\<PV>/\<part>.jsonl                     every other event (scalars, strings, enums,
 *                                                    connection events, structures): archive documents
 *   \<catalog>/snapshots/\<id>.json                    MASAR snapshots
 *
 * \<part>: the partition of the sample's (EPICS) time, UTC: "2026-12-06T08"
 * (hour), "2026-12-06" (day), "2026-12" (month), "all" (none). \<PV>: the
 * name with characters other than letters, digits and : . _ - as %XX.
 * flags: bit 0 scan acquisition, bit 1 IOC time stamp, bit 2 scalar.
 *
 * In NumPy (tools/masar/paras_runs.py does this):
 *   wf  = np.memmap("2026-12-06.f32x4096.dat", dtype="\<f4").reshape(-1, 4096)
 *   idx = np.fromfile("2026-12-06.f32x4096.idx",
 *                     dtype=[("t","\<i8"),("n","\<u4"),("sev","i1"),("stat","u1"),("flags","u1"),("pad","u1")])
 *
 * Values are stored in the IOC's element type (Sample::elementType), so
 * nothing is lost and a float waveform takes 4 bytes per point; unknown
 * types are stored as f64. A waveform whose length changes starts a file of
 * its own length in the same partition.
 *
 * Writing: append data then index (the index record commits it); a crash
 * leaves at most a partial record, cut away when the file is opened again.
 * Files are flushed every batch; storage.fsync adds fsync.
 *
 * Stages: written to stage 0. maintain() (the archiver's stage-mover thread)
 * appends every partition that ended more than move_grace_seconds ago to the
 * next stage's partition (hour files into the day file, ...), journalled so
 * a crash mid-move is undone and redone, then deletes the source; and
 * deletes partitions older than a stage's retention_days. Readers see all
 * stages; a row present twice during a move is returned once.
 */
#include "DBLayer.h"
#include "DBJson.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace paras {
namespace db {

namespace {

const std::size_t kIndexRecord = 16;
const uint8_t kFlagScan = 1, kFlagIocTime = 2, kFlagScalar = 4;

// ---- names -------------------------------------------------------------------------

/**
 * @brief A PV name becomes a directory name: characters a file system may not
 *        like are written as %XX, so any PV name is safe and reversible.
 */
std::string encodeName(const std::string& pv)
{
    std::string out;
    for(std::size_t i = 0; i < pv.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(pv[i]);
        if(std::isalnum(c) || c == ':' || c == '_' || c == '-' || (c == '.' && i > 0))
            out += static_cast<char>(c);
        else
        {
            char buf[4];
            std::snprintf(buf, sizeof buf, "%%%02X", c);
            out += buf;
        }
    }
    return out;
}

/**
 * @brief A name with its %XX escapes decoded (the reverse of the directory-name
 *        encoding).
 */
std::string decodeName(const std::string& s)
{
    std::string out;
    for(std::size_t i = 0; i < s.size(); ++i)
    {
        if(s[i] == '%' && i + 2 < s.size())
        {
            out += static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), 0, 16));
            i += 2;
        }
        else
            out += s[i];
    }
    return out;
}

int64_t floorDiv(int64_t a, int64_t b)
{
    int64_t q = a / b;
    if((a % b != 0) && ((a < 0) != (b < 0)))
        --q;
    return q;
}

/* Partition name of time `t` for granularity `kind`. */
/**
 * @brief The partition (file) a sample goes into, from its time in UTC: one
 *        file per hour, day or month.
 *
 * Ended partitions can then be moved or deleted as whole files.
 */
std::string partitionOf(TimeNs t, const std::string& kind)
{
    if(kind == "none")
        return "all";
    const std::time_t sec = static_cast<std::time_t>(floorDiv(t, 1000000000));
    std::tm u;
    ::gmtime_r(&sec, &u);
    char buf[32];
    if(kind == "hour")
        std::strftime(buf, sizeof buf, "%Y-%m-%dT%H", &u);
    else if(kind == "month")
        std::strftime(buf, sizeof buf, "%Y-%m", &u);
    else
        std::strftime(buf, sizeof buf, "%Y-%m-%d", &u);
    return buf;
}

/* [start, end) of a partition name; false if it is not one. */
/**
 * @brief The reverse: the time span a partition name covers (for queries and
 *        retention).
 */
bool partitionRange(const std::string& name, TimeNs& start, TimeNs& end)
{
    if(name == "all")
    {
        start = kTimeMin;
        end = kTimeMax;
        return true;
    }
    int y = 0, m = 1, d = 1, h = 0;
    std::tm u;
    std::memset(&u, 0, sizeof u);
    if(name.size() == 13 && std::sscanf(name.c_str(), "%4d-%2d-%2dT%2d", &y, &m, &d, &h) == 4)
    {
        u.tm_year = y - 1900; u.tm_mon = m - 1; u.tm_mday = d; u.tm_hour = h;
        start = static_cast<int64_t>(::timegm(&u)) * 1000000000LL;
        end = start + 3600LL * 1000000000LL;
        return true;
    }
    if(name.size() == 10 && std::sscanf(name.c_str(), "%4d-%2d-%2d", &y, &m, &d) == 3)
    {
        u.tm_year = y - 1900; u.tm_mon = m - 1; u.tm_mday = d;
        start = static_cast<int64_t>(::timegm(&u)) * 1000000000LL;
        end = start + 86400LL * 1000000000LL;
        return true;
    }
    if(name.size() == 7 && std::sscanf(name.c_str(), "%4d-%2d", &y, &m) == 2)
    {
        u.tm_year = y - 1900; u.tm_mon = m - 1; u.tm_mday = 1;
        start = static_cast<int64_t>(::timegm(&u)) * 1000000000LL;
        u.tm_mon += 1;
        end = static_cast<int64_t>(::timegm(&u)) * 1000000000LL;
        return true;
    }
    return false;
}

// ---- files -----------------------------------------------------------------------------

/** @brief Create `path` and its parents (mkdir -p). */
bool makeDirs(const std::string& path, std::string& error)
{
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

/** @brief The entries of `dir` (without . and ..). */
std::vector<std::string> listDir(const std::string& dir)
{
    std::vector<std::string> out;
    if(DIR* d = ::opendir(dir.c_str()))
    {
        while(dirent* e = ::readdir(d))
            if(e->d_name[0] != '.')
                out.push_back(e->d_name);
        ::closedir(d);
    }
    std::sort(out.begin(), out.end());
    return out;
}

/** @brief The size of a file, or -1. */
off_t fileSize(const std::string& path)
{
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 ? st.st_size : -1;
}

/**
 * @brief write() may write fewer bytes than asked (signals, full pipes): loop
 *        until all are written.
 */
bool writeAll(int fd, const char* data, std::size_t n)
{
    while(n > 0)
    {
        const ssize_t w = ::write(fd, data, n);
        if(w < 0)
        {
            if(errno == EINTR)
                continue;
            return false;
        }
        data += w;
        n -= static_cast<std::size_t>(w);
    }
    return true;
}

/** @brief Read exactly `n` bytes at `offset` (pread, retrying short reads). */
bool readAt(int fd, char* data, std::size_t n, off_t offset)
{
    while(n > 0)
    {
        const ssize_t r = ::pread(fd, data, n, offset);
        if(r <= 0)
        {
            if(r < 0 && errno == EINTR)
                continue;
            return false;
        }
        data += r;
        n -= static_cast<std::size_t>(r);
        offset += r;
    }
    return true;
}

/**
 * @brief A whole file into `out`.
 *
 * @return false when it cannot be read
 */
bool readFile(const std::string& path, std::string& out)
{
    std::ifstream in(path.c_str(), std::ios::binary);
    if(!in)
        return false;
    std::stringstream s;
    s << in.rdbuf();
    out = s.str();
    return true;
}

// ---- element conversion -------------------------------------------------------------------

/**
 * @brief Little-endian encoding byte by byte, so the files are the same on
 *        every CPU and NumPy reads them with dtype "\<f4", "\<i8" ...
 */
template<class T> void putLE(char* p, T v)
{
    uint64_t bits = 0;
    std::memcpy(&bits, &v, sizeof(T));
    for(std::size_t b = 0; b < sizeof(T); ++b)
        p[b] = static_cast<char>((bits >> (8 * b)) & 0xff);
}

/** @brief A little-endian value of type T from `p`. */
template<class T> T getLE(const char* p)
{
    uint64_t bits = 0;
    for(std::size_t b = 0; b < sizeof(T); ++b)
        bits |= static_cast<uint64_t>(static_cast<unsigned char>(p[b])) << (8 * b);
    T v;
    std::memcpy(&v, &bits, sizeof(T));
    return v;
}

/**
 * @brief Storing a value in a smaller integer type: clamp to its range (NaN ->
 *        0) instead of the undefined behaviour of an out-of-range conversion.
 */
template<class T> T clampInt(double v)
{
    if(std::isnan(v))
        return 0;
    const double lo = static_cast<double>(std::numeric_limits<T>::min());
    const double hi = static_cast<double>(std::numeric_limits<T>::max());
    return static_cast<T>(v < lo ? lo : (v > hi ? hi : std::llround(v)));
}

/** @brief Pack `n` values of element type `t` little-endian into `out`. */
void encodeElements(const std::string& t, const std::vector<double>& v, std::size_t n, char* out)
{
    const std::size_t size = elementSize(t);
    for(std::size_t i = 0; i < n; ++i)
    {
        const double x = i < v.size() ? v[i] : 0.0;
        char* p = out + i * size;
        if(t == "f32") putLE<float>(p, static_cast<float>(x));
        else if(t == "i32") putLE<int32_t>(p, clampInt<int32_t>(x));
        else if(t == "i16") putLE<int16_t>(p, clampInt<int16_t>(x));
        else if(t == "i8") putLE<int8_t>(p, clampInt<int8_t>(x));
        else if(t == "u32") putLE<uint32_t>(p, clampInt<uint32_t>(x));
        else if(t == "u16") putLE<uint16_t>(p, clampInt<uint16_t>(x));
        else if(t == "u8") putLE<uint8_t>(p, clampInt<uint8_t>(x));
        else if(t == "i64") putLE<int64_t>(p, clampInt<int64_t>(x));
        else if(t == "u64") putLE<uint64_t>(p, clampInt<uint64_t>(x));
        else putLE<double>(p, x);
    }
}

/** @brief Unpack `n` little-endian values of element type `t` into `v`. */
void decodeElements(const std::string& t, const char* in, std::size_t n, std::vector<double>& v)
{
    const std::size_t size = elementSize(t);
    v.resize(n);
    for(std::size_t i = 0; i < n; ++i)
    {
        const char* p = in + i * size;
        if(t == "f32") v[i] = getLE<float>(p);
        else if(t == "i32") v[i] = getLE<int32_t>(p);
        else if(t == "i16") v[i] = getLE<int16_t>(p);
        else if(t == "i8") v[i] = getLE<int8_t>(p);
        else if(t == "u32") v[i] = getLE<uint32_t>(p);
        else if(t == "u16") v[i] = getLE<uint16_t>(p);
        else if(t == "u8") v[i] = getLE<uint8_t>(p);
        else if(t == "i64") v[i] = static_cast<double>(getLE<int64_t>(p));
        else if(t == "u64") v[i] = static_cast<double>(getLE<uint64_t>(p));
        else v[i] = getLE<double>(p);
    }
}

/** @brief "\<part>.\<etype>x\<n>.dat" -> part, etype, n */
bool parseShapeFile(const std::string& file, std::string& part, std::string& etype, std::size_t& n)
{
    if(file.size() < 5 || file.compare(file.size() - 4, 4, ".dat") != 0)
        return false;
    const std::string stem = file.substr(0, file.size() - 4);
    const std::size_t dot = stem.find('.');
    if(dot == std::string::npos)
        return false;
    part = stem.substr(0, dot);
    const std::string shape = stem.substr(dot + 1);
    const std::size_t x = shape.find('x');
    if(x == std::string::npos)
        return false;
    etype = shape.substr(0, x);
    n = static_cast<std::size_t>(std::strtoull(shape.substr(x + 1).c_str(), 0, 10));
    return elementSize(etype) > 0 && n > 0;
}

/**
 * @brief "NO_ALARM" for severity and status 0, otherwise "" (the chunk files
 *        keep only the numbers).
 */
std::string alarmMessage(int severity, int status)
{
    if(severity == 0 && status == 0)
        return "NO_ALARM";
    return std::string();
}

// ---- one partition of one PV in one stage, as read ---------------------------------------

/**
 * @brief A "shape" is one element type and length (f32 x 4096): one .dat/.idx
 *        pair per shape and partition, so every record of a .dat file has the
 *        same size and the n-th waveform is at offset n * size.
 */
struct ShapeFiles
{
    std::string base;        ///< path without ".dat" / ".idx"
    std::string etype;
    std::size_t n;
};

/**
 * @brief One time partition of one PV in one stage: its directory, range and
 *        shape files (or JSON lines).
 */
struct Partition
{
    std::string dir;         ///< \<stage>/pv/\<PV>
    std::string name;
    TimeNs start, end;
    std::vector<ShapeFiles> shapes;
    bool jsonl;
};

/**
 * @brief Read the committed index records of a shape (count limited by both
 *        files).
 */
bool readIndex(const ShapeFiles& sh, std::string& idx, std::size_t& count)
{
    if(!readFile(sh.base + ".idx", idx))
        return false;
    const off_t dat = fileSize(sh.base + ".dat");
    const std::size_t rec = sh.n * elementSize(sh.etype);
    count = idx.size() / kIndexRecord;
    if(dat >= 0 && rec > 0)
        count = std::min(count, static_cast<std::size_t>(dat) / rec);
    return true;
}

// ---- writer handles -------------------------------------------------------------------------

/**
 * @brief The open .dat/.idx pair of one shape being written, with its record
 *        size and count.
 */
struct OpenShape
{
    int dat, idx;
    std::size_t record;      ///< bytes per data record
    std::size_t count;       ///< records committed
    double lastUse;
    /** @brief Not open. */
    OpenShape() : dat(-1), idx(-1), record(0), count(0), lastUse(0) {}
};

/** @brief Monotonic time in seconds. */
double steadyNow()
{
    using namespace std::chrono;
    return duration_cast<duration<double> >(steady_clock::now().time_since_epoch()).count();
}

/* Open for appending with a shared lock, making sure the path still names
 * the file we locked (the mover may have just moved it away). */
/**
 * @brief Opens a file and takes an advisory lock (flock), so the archiver's
 *        writer and the stage mover (another thread with its own store object)
 *        never write the same file at once.
 */
int openLocked(const std::string& path, std::string& error, int flags = O_RDWR)
{
    for(int attempt = 0; attempt < 5; ++attempt)
    {
        const int fd = ::open(path.c_str(), flags | O_CREAT | O_CLOEXEC, 0664);
        if(fd < 0)
        {
            error = "cannot open " + path + ": " + std::strerror(errno);
            return -1;
        }
        ::flock(fd, LOCK_SH);
        struct stat a, b;
        if(::fstat(fd, &a) == 0 && ::stat(path.c_str(), &b) == 0 && a.st_ino == b.st_ino && a.st_dev == b.st_dev)
            return fd;
        ::close(fd);                              // replaced meanwhile: open the new one
    }
    error = "cannot open " + path + " (keeps being replaced)";
    return -1;
}

// ---- the store -----------------------------------------------------------------------------

/**
 * @brief The "chunks" store: waveforms and scalars in fixed-size binary records
 *        per PV, shape and time partition, moved between stages (hot to cold)
 *        and expired by maintain().
 */
class ChunkStore : public IArchiveStore
{
public:
    /**
     * @brief A chunk store per `c`; it opens its catalog store if one is
     *        configured.
     */
    explicit ChunkStore(const StoreConfig& c) : config_(c), open_(), catalog_(), infoWritten_()
    {
        std::string err;
        StoreConfig cat;
        cat.type = "files";
        cat.directory = c.catalog.empty() ? c.stages.back().directory + "/catalog" : c.catalog;
        catalog_ = createFileStore(cat, err);
    }

    /** @brief Closes every open file. */
    ~ChunkStore() override { closeAll(); }

    std::string describe() const override
    {
        std::string out = "chunks";
        for(std::size_t i = 0; i < config_.stages.size(); ++i)
        {
            const StageConfig& s = config_.stages[i];
            out += (i ? " -> " : " ") + s.name + " " + s.directory + " (" + s.partition +
                   (s.retentionDays > 0 ? ", " + numberText(s.retentionDays) + " days" : std::string()) + ")";
        }
        return out;
    }

    // ---- writing ----

    /**
     * @brief Numeric waveforms go to the binary .dat/.idx files of their shape;
     *        every other event is appended as a JSON line.
     *
     * The data record is written before its index record: a reader only trusts
     * rows the index lists, so a crash between the two loses at most the
     * half-written row.
     */
    bool write(const std::vector<Sample>& batch, std::string& error) override
    {
        const StageConfig& stage = config_.stages[0];
        std::map<std::string, std::string> jsonl;           // path -> lines
        std::set<OpenShape*> touched;
        for(std::size_t i = 0; i < batch.size(); ++i)
        {
            const Sample& s = batch[i];
            const std::string dir = stage.directory + "/pv/" + encodeName(s.pv);
            const std::string part = partitionOf(s.time, stage.partition);
            const bool binary = s.kind == Sample::NUMBER && s.array && !s.numbers.empty() && s.structureJson.empty() &&
                                s.isValue();
            if(!binary)
            {
                std::string& text = jsonl[dir + "/" + part + ".jsonl"];
                text += encodeDocument(s);
                text += '\n';
                continue;
            }
            const std::string etype = elementSize(s.elementType) > 0 ? s.elementType : std::string("f64");
            const std::string base = dir + "/" + part + "." + etype + "x" + std::to_string(s.numbers.size());
            OpenShape* f = openShape(dir, base, etype, s, error);
            if(f == 0)
                return false;
            std::string record(f->record, '\0');
            encodeElements(etype, s.numbers, s.numbers.size(), &record[0]);
            char ix[kIndexRecord];
            std::memset(ix, 0, sizeof ix);
            putLE<int64_t>(ix, s.time);
            putLE<uint32_t>(ix + 8, static_cast<uint32_t>(s.numbers.size()));
            ix[12] = static_cast<char>(s.hasAlarm ? std::max(-1, std::min(127, s.severity)) : -1);
            ix[13] = static_cast<char>(std::max(0, std::min(255, s.status)));
            ix[14] = static_cast<char>((s.acquisition == "scan" ? kFlagScan : 0) | (s.iocTime ? kFlagIocTime : 0));
            if(!writeAll(f->dat, record.data(), record.size()) || !writeAll(f->idx, ix, sizeof ix))
            {
                error = "chunks: cannot write " + base + ": " + std::strerror(errno);
                closeShape(base);
                return false;
            }
            ++f->count;
            touched.insert(f);
            if(s.hasAlarm && s.severity != 0 && !s.message.empty())
            {
                std::string line = "{\"t\":" + std::to_string(s.time) + ",\"m\":";
                jsonQuote(line, s.message);
                jsonl[base + ".msg.jsonl"] += line + "}\n";
            }
        }
        for(std::map<std::string, std::string>::iterator it = jsonl.begin(); it != jsonl.end(); ++it)
        {
            const std::string dir = it->first.substr(0, it->first.rfind('/'));
            if(!makeDirs(dir, error))
                return false;
            const int fd = openLocked(it->first, error, O_WRONLY | O_APPEND);
            if(fd < 0 || !writeAll(fd, it->second.data(), it->second.size()) ||
               (config_.fsync && ::fsync(fd) != 0))
            {
                error = "chunks: cannot write " + it->first + ": " + std::strerror(errno);
                if(fd >= 0)
                    ::close(fd);
                return false;
            }
            ::close(fd);
        }
        if(config_.fsync)
            for(std::set<OpenShape*>::iterator it = touched.begin(); it != touched.end(); ++it)
                if(::fsync((*it)->dat) != 0 || ::fsync((*it)->idx) != 0)
                {
                    error = std::string("chunks: fsync: ") + std::strerror(errno);
                    return false;
                }
        closeIdle();
        return true;
    }

    // ---- reading ----

    bool listPVs(std::vector<std::string>& pvs, std::string& error) override
    {
        std::set<std::string> names;
        for(std::size_t s = 0; s < config_.stages.size(); ++s)
        {
            const std::vector<std::string> dirs = listDir(config_.stages[s].directory + "/pv");
            for(std::size_t i = 0; i < dirs.size(); ++i)
                names.insert(decodeName(dirs[i]));
        }
        pvs.assign(names.begin(), names.end());
        (void)error;
        return true;
    }

    bool history(const HistoryQuery& q, std::vector<Sample>& out, std::string& error) override
    {
        out.clear();
        const std::vector<Partition> parts = partitions(q.pv, q.start, q.end);
        const std::size_t cap = q.limit > 0 ? q.limit + q.limit / 8 + 8 : 0;
        Info info = readInfo(q.pv);
        for(std::size_t p = 0; p < parts.size(); ++p)
        {
            const Partition& part = parts[p];
            if(part.jsonl)
                readJsonl(part.dir + "/" + part.name + ".jsonl", [&](const Sample& s) {
                    if(s.time >= q.start && s.time <= q.end && (!q.valuesOnly || s.isValue()))
                        out.push_back(s);
                    return true;
                });
            for(std::size_t k = 0; k < part.shapes.size(); ++k)
                if(!readRows(q.pv, info, part.shapes[k], q.start, q.end, kTimeMin, out, error))
                    return false;
            /* Partitions come oldest first: stop once enough are past the limit. */
            if(cap > 0 && out.size() >= cap && p + 1 < parts.size() && parts[p + 1].start > part.end)
                break;
        }
        std::stable_sort(out.begin(), out.end(), [](const Sample& a, const Sample& b) { return a.time < b.time; });
        removeDuplicates(out);
        if(q.limit > 0 && out.size() > q.limit)
            out.resize(q.limit);
        return true;
    }

    bool latest(const std::string& pv, TimeNs at, Sample& out, bool& found, std::string& error) override
    {
        found = false;
        std::vector<Partition> parts = partitions(pv, kTimeMin, at);
        std::sort(parts.begin(), parts.end(), [](const Partition& a, const Partition& b) { return a.start > b.start; });
        Info info = readInfo(pv);
        for(std::size_t p = 0; p < parts.size(); ++p)
        {
            const Partition& part = parts[p];
            if(found && out.time >= part.end)
                break;                                   // nothing newer in older partitions
            if(part.jsonl)
                latestJsonl(part.dir + "/" + part.name + ".jsonl", at, out, found);
            for(std::size_t k = 0; k < part.shapes.size(); ++k)
            {
                std::string idx;
                std::size_t count = 0;
                if(!readIndex(part.shapes[k], idx, count))
                    continue;
                std::size_t best = count;
                TimeNs bestTime = found ? out.time : kTimeMin;
                for(std::size_t r = 0; r < count; ++r)
                {
                    const TimeNs t = getLE<int64_t>(&idx[r * kIndexRecord]);
                    if(t <= at && t >= bestTime)
                    {
                        best = r;
                        bestTime = t;
                    }
                }
                if(best < count)
                {
                    std::vector<Sample> one;
                    if(!readRows(pv, info, part.shapes[k], bestTime, bestTime, kTimeMin, one, error))
                        return false;
                    if(!one.empty())
                    {
                        out = one.back();
                        found = true;
                    }
                }
            }
        }
        return true;
    }

    // ---- snapshots (catalog) ----

    bool saveSnapshot(const Snapshot& s, std::string& id, std::string& error) override
    {
        return catalog_ && catalog_->saveSnapshot(s, id, error);
    }
    bool listSnapshots(const std::string& name, std::vector<SnapshotInfo>& out, std::string& error) override
    {
        return catalog_ && catalog_->listSnapshots(name, out, error);
    }
    bool loadSnapshot(const std::string& id, Snapshot& out, bool& found, std::string& error) override
    {
        return catalog_ && catalog_->loadSnapshot(id, out, found, error);
    }

    // ---- stages ----

    /**
     * @brief The stage mover's work (run on its own thread): move partitions
     *        that ended more than move_grace_seconds ago to the next stage, and
     *        delete partitions older than a stage's retention.
     */
    bool maintain(TimeNs now, std::string& report, std::string& error) override
    {
        report.clear();
        uint64_t movedParts = 0, movedBytes = 0, deletedParts = 0, deletedBytes = 0;
        for(std::size_t s = 0; s < config_.stages.size(); ++s)
        {
            const StageConfig& stage = config_.stages[s];
            const std::string root = stage.directory + "/pv";
            const std::vector<std::string> pvs = listDir(root);
            for(std::size_t i = 0; i < pvs.size(); ++i)
            {
                const std::string dir = root + "/" + pvs[i];
                recoverJournals(dir);
                std::map<std::string, std::vector<std::string> > byPart;   // partition -> files
                const std::vector<std::string> files = listDir(dir);
                for(std::size_t f = 0; f < files.size(); ++f)
                {
                    const std::size_t dot = files[f].find('.');
                    if(dot == std::string::npos || files[f] == "info.json")
                        continue;
                    byPart[files[f].substr(0, dot)].push_back(files[f]);
                }
                for(std::map<std::string, std::vector<std::string> >::iterator p = byPart.begin(); p != byPart.end(); ++p)
                {
                    TimeNs start, end;
                    if(!partitionRange(p->first, start, end))
                        continue;
                    const bool expired = stage.retentionDays > 0 && end != kTimeMax &&
                                         end < now - static_cast<TimeNs>(stage.retentionDays * 86400.0 * 1e9);
                    if(expired)
                    {
                        for(std::size_t f = 0; f < p->second.size(); ++f)
                        {
                            const off_t size = fileSize(dir + "/" + p->second[f]);
                            if(::unlink((dir + "/" + p->second[f]).c_str()) == 0 && size > 0)
                                deletedBytes += static_cast<uint64_t>(size);
                        }
                        ++deletedParts;
                        continue;
                    }
                    if(s + 1 < config_.stages.size() && end != kTimeMax &&
                       end + static_cast<TimeNs>(config_.moveGraceSeconds * 1e9) < now)
                    {
                        uint64_t bytes = 0;
                        if(!movePartition(dir, pvs[i], p->first, start, p->second, config_.stages[s + 1], bytes, error))
                            return false;
                        if(bytes > 0 || !p->second.empty())
                        {
                            ++movedParts;
                            movedBytes += bytes;
                        }
                    }
                }
            }
        }
        if(movedParts || deletedParts)
        {
            char buf[160];
            std::snprintf(buf, sizeof buf, "moved %llu partitions (%.1f MB), deleted %llu (%.1f MB)",
                          static_cast<unsigned long long>(movedParts), movedBytes / 1e6,
                          static_cast<unsigned long long>(deletedParts), deletedBytes / 1e6);
            report = buf;
        }
        return true;
    }

private:
    /** @brief What a PV's info.json records. */
    struct Info { std::string protocol, archiver, typeId; };

    /** @brief The info of PV `pv` from the first stage that has it. */
    Info readInfo(const std::string& pv)
    {
        Info info;
        for(std::size_t s = 0; s < config_.stages.size(); ++s)
        {
            std::string text;
            if(!readFile(config_.stages[s].directory + "/pv/" + encodeName(pv) + "/info.json", text))
                continue;
            Sample probe;
            std::string err;
            /* info.json is a small archive-style document. */
            if(decodeDocument(text, probe, err))
            {
                info.protocol = probe.protocol;
                info.archiver = probe.archiver;
                info.typeId = probe.typeId;
                return info;
            }
        }
        return info;
    }

    /**
     * @brief Write the info.json of a PV directory once per protocol and type.
     */
    void writeInfo(const std::string& dir, const Sample& s)
    {
        const std::string key = dir + "|" + s.protocol + "|" + s.typeId;
        if(infoWritten_.count(key))
            return;
        Sample meta;
        meta.pv = s.pv;
        meta.protocol = s.protocol;
        meta.archiver = s.archiver;
        meta.typeId = s.typeId;
        meta.event = "info";
        meta.time = s.time;
        const std::string tmp = dir + "/info.json.tmp";
        std::ofstream out(tmp.c_str());
        out << encodeDocument(meta) << "\n";
        out.close();
        ::rename(tmp.c_str(), (dir + "/info.json").c_str());
        infoWritten_.insert(key);
    }

    /**
     * @brief The open files of one shape, opening (and creating) them if
     *        needed.
     *
     * @return null with `error` on failure
     */
    OpenShape* openShape(const std::string& dir, const std::string& base, const std::string& etype, const Sample& s,
                         std::string& error)
    {
        std::map<std::string, OpenShape>::iterator it = open_.find(base);
        if(it != open_.end())
        {
            it->second.lastUse = steadyNow();
            return &it->second;
        }
        if(!makeDirs(dir, error))
            return 0;
        writeInfo(dir, s);
        OpenShape f;
        f.record = s.numbers.size() * elementSize(etype);
        f.dat = openLocked(base + ".dat", error);
        if(f.dat < 0)
            return 0;
        f.idx = openLocked(base + ".idx", error);
        if(f.idx < 0)
        {
            ::close(f.dat);
            return 0;
        }
        /* Cut a partial record left by a crash: data and index agree. */
        struct stat ds, is;
        ::fstat(f.dat, &ds);
        ::fstat(f.idx, &is);
        f.count = std::min(static_cast<std::size_t>(is.st_size) / kIndexRecord,
                           static_cast<std::size_t>(ds.st_size) / f.record);
        if(static_cast<std::size_t>(ds.st_size) != f.count * f.record)
            if(::ftruncate(f.dat, static_cast<off_t>(f.count * f.record)) != 0) {}
        if(static_cast<std::size_t>(is.st_size) != f.count * kIndexRecord)
            if(::ftruncate(f.idx, static_cast<off_t>(f.count * kIndexRecord)) != 0) {}
        ::lseek(f.dat, 0, SEEK_END);
        ::lseek(f.idx, 0, SEEK_END);
        f.lastUse = steadyNow();
        return &(open_[base] = f);
    }

    /** @brief Close the files of one shape. */
    void closeShape(const std::string& base)
    {
        std::map<std::string, OpenShape>::iterator it = open_.find(base);
        if(it == open_.end())
            return;
        ::close(it->second.dat);
        ::close(it->second.idx);
        open_.erase(it);
    }

    /**
     * @brief Files not written for 30 s are closed: the mover can only move
     *        closed files.
     */
    void closeIdle()
    {
        const double now = steadyNow();
        for(std::map<std::string, OpenShape>::iterator it = open_.begin(); it != open_.end();)
        {
            if(now - it->second.lastUse > 30.0)
            {
                ::close(it->second.dat);
                ::close(it->second.idx);
                open_.erase(it++);
            }
            else
                ++it;
        }
    }

    /** @brief Close every open shape. */
    void closeAll()
    {
        for(std::map<std::string, OpenShape>::iterator it = open_.begin(); it != open_.end(); ++it)
        {
            ::close(it->second.dat);
            ::close(it->second.idx);
        }
        open_.clear();
    }

    /**
     * @brief Partitions of `pv` overlapping [start, end], every stage, oldest
     *        first.
     */
    std::vector<Partition> partitions(const std::string& pv, TimeNs start, TimeNs end) const
    {
        std::vector<Partition> out;
        for(std::size_t s = 0; s < config_.stages.size(); ++s)
        {
            const std::string dir = config_.stages[s].directory + "/pv/" + encodeName(pv);
            std::map<std::string, Partition> parts;
            const std::vector<std::string> files = listDir(dir);
            for(std::size_t f = 0; f < files.size(); ++f)
            {
                std::string part, etype;
                std::size_t n = 0;
                bool isJsonl = false;
                if(parseShapeFile(files[f], part, etype, n))
                    ;
                else if(files[f].size() > 6 && files[f].compare(files[f].size() - 6, 6, ".jsonl") == 0 &&
                        files[f].find('.') == files[f].size() - 6)
                {
                    part = files[f].substr(0, files[f].size() - 6);
                    isJsonl = true;
                }
                else
                    continue;
                TimeNs ps, pe;
                if(!partitionRange(part, ps, pe) || pe <= start || ps > end)
                    continue;
                Partition& p = parts[part];
                p.dir = dir;
                p.name = part;
                p.start = ps;
                p.end = pe;
                if(isJsonl)
                    p.jsonl = true;
                else
                {
                    ShapeFiles sh;
                    sh.base = dir + "/" + files[f].substr(0, files[f].size() - 4);
                    sh.etype = etype;
                    sh.n = n;
                    p.shapes.push_back(sh);
                }
            }
            for(std::map<std::string, Partition>::iterator it = parts.begin(); it != parts.end(); ++it)
                out.push_back(it->second);
        }
        std::stable_sort(out.begin(), out.end(), [](const Partition& a, const Partition& b) { return a.start < b.start; });
        return out;
    }

    /** @brief Rows of one shape with time in [start, end]. */
    bool readRows(const std::string& pv, const Info& info, const ShapeFiles& sh, TimeNs start, TimeNs end, TimeNs,
                  std::vector<Sample>& out, std::string& error)
    {
        std::string idx;
        std::size_t count = 0;
        if(!readIndex(sh, idx, count))
            return true;
        std::map<TimeNs, std::string> messages;
        std::string msgText;
        if(readFile(sh.base + ".msg.jsonl", msgText))
        {
            std::stringstream in(msgText);
            std::string line;
            while(std::getline(in, line))
            {
                const std::size_t t = line.find("\"t\":");
                const std::size_t m = line.find("\"m\":\"");
                if(t == std::string::npos || m == std::string::npos)
                    continue;
                Sample tmp;
                std::string err;
                std::string value = line.substr(m + 4, line.rfind('}') - m - 4);
                if(tmp.setValueJson(value, err) && !tmp.strings.empty())
                    messages[std::strtoll(line.c_str() + t + 4, 0, 10)] = tmp.strings[0];
            }
        }
        const int fd = ::open((sh.base + ".dat").c_str(), O_RDONLY | O_CLOEXEC);
        if(fd < 0)
            return true;
        const std::size_t record = sh.n * elementSize(sh.etype);
        std::string buffer(record, '\0');
        for(std::size_t r = 0; r < count; ++r)
        {
            const char* ix = &idx[r * kIndexRecord];
            const TimeNs t = getLE<int64_t>(ix);
            if(t < start || t > end)
                continue;
            if(!readAt(fd, &buffer[0], record, static_cast<off_t>(r * record)))
            {
                ::close(fd);
                error = "chunks: cannot read " + sh.base + ".dat";
                return false;
            }
            Sample s;
            s.pv = pv;
            s.protocol = info.protocol;
            s.archiver = info.archiver;
            s.typeId = info.typeId;
            s.event = "value";
            s.time = t;
            const uint8_t flags = static_cast<uint8_t>(ix[14]);
            s.acquisition = (flags & kFlagScan) ? "scan" : "monitor";
            s.iocTime = (flags & kFlagIocTime) != 0;
            s.receivedMs = floorDiv(t, 1000000);
            s.kind = Sample::NUMBER;
            s.array = true;
            s.elementType = sh.etype;
            const std::size_t n = std::min<std::size_t>(getLE<uint32_t>(ix + 8), sh.n);
            decodeElements(sh.etype, buffer.data(), n, s.numbers);
            const int8_t severity = static_cast<int8_t>(ix[12]);
            if(severity >= 0)
            {
                s.hasAlarm = true;
                s.severity = severity;
                s.status = static_cast<uint8_t>(ix[13]);
                std::map<TimeNs, std::string>::const_iterator m = messages.find(t);
                s.message = m != messages.end() ? m->second : alarmMessage(s.severity, s.status);
            }
            out.push_back(s);
        }
        ::close(fd);
        return true;
    }

    /** @brief Call `f` with each line of a JSON-lines file. */
    template<class F> static void readJsonl(const std::string& path, F f)
    {
        std::ifstream in(path.c_str());
        std::string line;
        while(std::getline(in, line))
        {
            Sample s;
            std::string err;
            if(!line.empty() && decodeDocument(line, s, err) && !f(s))
                break;
        }
    }

    /**
     * @brief The newest value at or before `at`, reading the file backwards
     *        (lines are in arrival order, close to time order; a minute of
     *        disorder is allowed for).
     */
    static void latestJsonl(const std::string& path, TimeNs at, Sample& out, bool& found)
    {
        const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if(fd < 0)
            return;
        struct stat st;
        ::fstat(fd, &st);
        off_t pos = st.st_size;
        std::string carry;
        const std::size_t block = 1 << 16;
        const TimeNs slack = 60LL * 1000000000LL;
        bool stop = false;
        while(pos > 0 && !stop)
        {
            const std::size_t n = static_cast<std::size_t>(std::min<off_t>(pos, static_cast<off_t>(block)));
            pos -= static_cast<off_t>(n);
            std::string chunk(n, '\0');
            if(!readAt(fd, &chunk[0], n, pos))
                break;
            carry = chunk + carry;
            std::size_t end = carry.size();
            while(!stop)
            {
                const std::size_t nl = end == 0 ? std::string::npos : carry.rfind('\n', end - 1);
                if(nl == std::string::npos && pos > 0)
                    break;                                     // need more of the file
                const std::size_t begin = nl == std::string::npos ? 0 : nl + 1;
                const std::string line = carry.substr(begin, end - begin);
                Sample s;
                std::string err;
                if(!line.empty() && decodeDocument(line, s, err))
                {
                    if(s.isValue() && s.time <= at && (!found || s.time > out.time))
                    {
                        out = s;
                        found = true;
                    }
                    if(found && s.time < out.time - slack)
                        stop = true;
                }
                if(nl == std::string::npos)
                {
                    end = 0;
                    break;
                }
                end = nl;
            }
            carry.resize(end);
        }
        ::close(fd);
    }

    /* Journal: "<file> <size>" per target file, before appending to them. */
    /**
     * @brief Before appending to files in the next stage, the mover writes
     *        their sizes to a journal.
     *
     * After a crash mid-move, the files are cut back to those sizes, so the
     * move can simply be done again.
     */
    static void recoverJournals(const std::string& dir)
    {
        const std::vector<std::string> files = listDirAll(dir);
        for(std::size_t i = 0; i < files.size(); ++i)
        {
            const std::string& f = files[i];
            if(f.size() < 7 || f[0] != '.' || f.compare(f.size() - 5, 5, ".move") != 0)
                continue;
            std::ifstream in((dir + "/" + f).c_str());
            std::string name;
            long long size;
            while(in >> name >> size)
                if(::truncate((dir + "/" + name).c_str(), static_cast<off_t>(size)) != 0 && size == 0)
                    ::unlink((dir + "/" + name).c_str());
            ::unlink((dir + "/" + f).c_str());
        }
    }

    /** @brief All entries of `dir`, with their full paths. */
    static std::vector<std::string> listDirAll(const std::string& dir)
    {
        std::vector<std::string> out;
        if(DIR* d = ::opendir(dir.c_str()))
        {
            while(dirent* e = ::readdir(d))
                if(std::strcmp(e->d_name, ".") != 0 && std::strcmp(e->d_name, "..") != 0)
                    out.push_back(e->d_name);
            ::closedir(d);
        }
        return out;
    }

    /**
     * @brief Append one partition's files to the next stage, then delete them.
     */
    bool movePartition(const std::string& dir, const std::string& encodedPv, const std::string& part, TimeNs start,
                       const std::vector<std::string>& files, const StageConfig& next, uint64_t& bytes, std::string& error)
    {
        const std::string targetDir = next.directory + "/pv/" + encodedPv;
        const std::string targetPart = partitionOf(start, next.partition);
        if(!makeDirs(targetDir, error))
            return false;
        /* Exclusive locks: skip (until the next round) what the writer still has open. */
        std::vector<int> locks;
        for(std::size_t f = 0; f < files.size(); ++f)
        {
            const int fd = ::open((dir + "/" + files[f]).c_str(), O_RDONLY | O_CLOEXEC);
            if(fd < 0)
                continue;
            if(::flock(fd, LOCK_EX | LOCK_NB) != 0)
            {
                ::close(fd);
                for(std::size_t k = 0; k < locks.size(); ++k)
                    ::close(locks[k]);
                return true;
            }
            locks.push_back(fd);
        }
        std::vector<std::pair<std::string, std::string> > moves;   // source file -> target file name
        for(std::size_t f = 0; f < files.size(); ++f)
            moves.push_back(std::make_pair(files[f], targetPart + files[f].substr(part.size())));
        /* Journal the target sizes, so a crash during the append is undone. */
        const std::string journal = targetDir + "/." + targetPart + ".move";
        {
            std::ofstream j(journal.c_str());
            for(std::size_t m = 0; m < moves.size(); ++m)
            {
                const off_t size = fileSize(targetDir + "/" + moves[m].second);
                j << moves[m].second << " " << (size < 0 ? 0 : size) << "\n";
            }
            j.flush();
            if(!j)
            {
                error = "chunks: cannot write journal " + journal;
                for(std::size_t k = 0; k < locks.size(); ++k)
                    ::close(locks[k]);
                return false;
            }
        }
        bool ok = true;
        /* Data before index, and only whole records, so the target stays consistent. */
        std::vector<std::size_t> order;
        for(std::size_t m = 0; m < moves.size(); ++m)
            if(moves[m].first.find(".idx") == std::string::npos)
                order.push_back(m);
        for(std::size_t m = 0; m < moves.size(); ++m)
            if(moves[m].first.find(".idx") != std::string::npos)
                order.push_back(m);
        for(std::size_t o = 0; o < order.size() && ok; ++o)
        {
            const std::pair<std::string, std::string>& mv = moves[order[o]];
            std::string data;
            if(!readFile(dir + "/" + mv.first, data))
                continue;
            std::string partName, etype;
            std::size_t n = 0;
            const std::string& src = mv.first;
            if(parseShapeFile(src, partName, etype, n) ||
               (src.size() > 4 && src.compare(src.size() - 4, 4, ".idx") == 0))
            {
                /* Whole committed records only (index and data agree). */
                const std::string stem = src.substr(0, src.size() - 4);
                std::string e2;
                std::size_t n2 = 0;
                std::string pn;
                if(parseShapeFile(stem + ".dat", pn, e2, n2))
                {
                    const off_t idxSize = fileSize(dir + "/" + stem + ".idx");
                    const off_t datSize = fileSize(dir + "/" + stem + ".dat");
                    const std::size_t rec = n2 * elementSize(e2);
                    const std::size_t count = std::min(static_cast<std::size_t>(std::max<off_t>(idxSize, 0)) / kIndexRecord,
                                                       static_cast<std::size_t>(std::max<off_t>(datSize, 0)) / rec);
                    data.resize(std::min(data.size(), src.compare(src.size() - 4, 4, ".idx") == 0 ? count * kIndexRecord
                                                                                                    : count * rec));
                    /* And the target pair first made consistent. */
                    const std::string tstem = targetDir + "/" + mv.second.substr(0, mv.second.size() - 4);
                    const off_t ti = fileSize(tstem + ".idx"), td = fileSize(tstem + ".dat");
                    if(ti >= 0 && td >= 0 && src.compare(src.size() - 4, 4, ".dat") == 0)
                    {
                        const std::size_t tc = std::min(static_cast<std::size_t>(ti) / kIndexRecord,
                                                        static_cast<std::size_t>(td) / rec);
                        if(::truncate((tstem + ".dat").c_str(), static_cast<off_t>(tc * rec)) != 0 ||
                           ::truncate((tstem + ".idx").c_str(), static_cast<off_t>(tc * kIndexRecord)) != 0)
                            ok = false;
                    }
                }
            }
            const std::string target = targetDir + "/" + mv.second;
            const int fd = ::open(target.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0664);
            if(fd < 0 || !writeAll(fd, data.data(), data.size()) || ::fsync(fd) != 0)
            {
                error = "chunks: cannot append to " + target + ": " + std::strerror(errno);
                ok = false;
            }
            if(fd >= 0)
                ::close(fd);
            bytes += data.size();
        }
        if(ok)
        {
            for(std::size_t f = 0; f < files.size(); ++f)
                ::unlink((dir + "/" + files[f]).c_str());
            ::unlink(journal.c_str());
            /* The PV's info travels with its first partition. */
            std::string info;
            if(fileSize(targetDir + "/info.json") < 0 && readFile(dir + "/info.json", info))
            {
                std::ofstream out((targetDir + "/info.json").c_str());
                out << info;
            }
        }
        for(std::size_t k = 0; k < locks.size(); ++k)
            ::close(locks[k]);
        if(!ok)
            recoverJournals(targetDir);
        return ok;
    }

    StoreConfig config_;
    std::map<std::string, OpenShape> open_;
    std::unique_ptr<IArchiveStore> catalog_;
    std::set<std::string> infoWritten_;
};

} // namespace

/**
 * @brief Create a chunk store; without stages it gets one default stage.
 *
 * @return null with `error` on failure
 */
std::unique_ptr<IArchiveStore> createChunkStore(const StoreConfig& configIn, std::string& error)
{
    StoreConfig c = configIn;
    if(c.stages.empty())
    {
        StageConfig s;
        s.name = "archive";
        s.directory = c.directory;
        s.partition = "day";
        c.stages.push_back(s);
    }
    for(std::size_t i = 0; i < c.stages.size(); ++i)
    {
        StageConfig& s = c.stages[i];
        if(s.directory.empty())
        {
            error = "chunks: stage " + std::to_string(i) + " has no directory";
            return std::unique_ptr<IArchiveStore>();
        }
        if(s.partition != "hour" && s.partition != "day" && s.partition != "month" && s.partition != "none")
        {
            error = "chunks: stage partition must be hour, day, month or none";
            return std::unique_ptr<IArchiveStore>();
        }
        if(s.name.empty())
            s.name = "stage" + std::to_string(i);
        if(s.retentionDays < 0)
        {
            error = "chunks: retention_days must not be negative";
            return std::unique_ptr<IArchiveStore>();
        }
        if(i > 0)
        {
            /* A later stage must be at least as coarse: hour -> day -> month. */
            const char* order[] = {"hour", "day", "month", "none"};
            int a = 0, b = 0;
            for(int k = 0; k < 4; ++k)
            {
                if(c.stages[i - 1].partition == order[k]) a = k;
                if(s.partition == order[k]) b = k;
            }
            if(b < a)
            {
                error = "chunks: stage " + s.name + " must not have finer partitions than the stage before it";
                return std::unique_ptr<IArchiveStore>();
            }
        }
    }
    if(c.moveGraceSeconds < 0)
        c.moveGraceSeconds = 0;
    return std::unique_ptr<IArchiveStore>(new ChunkStore(c));
}

} // namespace db
} // namespace paras
