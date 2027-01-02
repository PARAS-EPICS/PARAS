// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file Archiver.cpp
 * @brief PARAS data archiver: logs PVs over Channel Access or pvAccess (chosen
 *        per PV) to a database through the DBLayer (PostgreSQL, Redis, MongoDB,
 *        files; DBLayer/DBLayer.h), using the PARAS client core.
 *
 * Implements Archiver.h.
 */
#include "Archiver.h"
#include "Json.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <limits>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fstream>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace paras {
namespace archiver {

namespace {

/**
 * @brief Two clocks: wall clock time (UTC, for the "received" time stored) and
 *        a steady clock that never jumps (for scan periods and flush
 *        intervals).
 */
double wallClock()
{
    using namespace std::chrono;
    return duration_cast<duration<double> >(system_clock::now().time_since_epoch()).count();
}

/** @brief Monotonic time in seconds. */
double steadyClock()
{
    using namespace std::chrono;
    return duration_cast<duration<double> >(steady_clock::now().time_since_epoch()).count();
}

// ---- JSON output ------------------------------------------------------------

/**
 * @brief Small JSON writers: the documents are built as text directly (fast, no
 *        library), with the escaping JSON requires.
 */
void jsonString(std::string& out, const std::string& s)
{
    out += '"';
    for(std::size_t i = 0; i < s.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        switch(c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if(c < 0x20)
            {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            }
            else
                out += static_cast<char>(c);
        }
    }
    out += '"';
}

/**
 * @brief JSON has no NaN or infinity; whole numbers are written without a
 *        decimal point.
 */
void jsonNumber(std::string& out, double v)
{
    if(!std::isfinite(v))
    {
        out += "null";
        return;
    }
    char buf[40];
    if(v == std::floor(v) && std::fabs(v) < 9.007e15)
        std::snprintf(buf, sizeof buf, "%.0f", v);
    else
        std::snprintf(buf, sizeof buf, "%.17g", v);
    out += buf;
}

void jsonDate(std::string& out, int64_t milliseconds)
{
    out += "{\"$date\":{\"$numberLong\":\"";
    out += std::to_string(milliseconds);
    out += "\"}}";
}

/** @brief Append a client value as JSON (number, string, enum or array). */
void jsonValue(std::string& out, const client::Value& v)
{
    switch(v.kind())
    {
    case client::Value::ENUM:
        out += "{\"index\":";
        out += std::to_string(v.index());
        out += ",\"choice\":";
        jsonString(out, v.toString());
        out += '}';
        return;
    case client::Value::NUMBER:
        if(v.size() == 1)
            jsonNumber(out, v.numbers()[0]);
        else
        {
            out += '[';
            for(std::size_t i = 0; i < v.numbers().size(); ++i)
            {
                if(i) out += ',';
                jsonNumber(out, v.numbers()[i]);
            }
            out += ']';
        }
        return;
    case client::Value::STRING:
        if(v.size() == 1)
            jsonString(out, v.strings()[0]);
        else
        {
            out += '[';
            for(std::size_t i = 0; i < v.strings().size(); ++i)
            {
                if(i) out += ',';
                jsonString(out, v.strings()[i]);
            }
            out += ']';
        }
        return;
    default:
        out += "null";
    }
}

// ---- Files ------------------------------------------------------------------

/** @brief "mkdir -p": create each part of the path that does not exist yet. */
bool makeDirectories(const std::string& path, std::string& error)
{
    if(path.empty())
        return true;
    std::string partial;
    std::stringstream in(path);
    std::string part;
    if(path[0] == '/')
        partial = "/";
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
 * @brief Append lines[from, to) to the file `path`.
 *
 * @return false with `error` when it cannot be written
 */
bool appendLines(const std::string& path, const std::vector<std::string>& lines, std::size_t from,
                 std::size_t to, std::string& error)
{
    FILE* f = std::fopen(path.c_str(), "a");
    if(f == 0)
    {
        error = "cannot open " + path + ": " + std::strerror(errno);
        return false;
    }
    bool ok = true;
    for(std::size_t i = from; i < to && ok; ++i)
        ok = std::fwrite(lines[i].data(), 1, lines[i].size(), f) == lines[i].size() && std::fputc('\n', f) != EOF;
    ok = std::fflush(f) == 0 && ok;
    ok = ::fsync(::fileno(f)) == 0 && ok;
    if(std::fclose(f) != 0)
        ok = false;
    if(!ok)
        error = "cannot write " + path + ": " + std::strerror(errno);
    return ok;
}

} // namespace

// ---- Documents ------------------------------------------------------------------

/**
 * @brief One reading (or a connection event) as a Sample, the binary form
 *        queued and handed to the stores.
 *
 * The IOC's time stamp is used when it has one; otherwise the time it was
 * received, marked time_source "received".
 */
db::Sample makeSample(const Config& config, const PVConfig& pv, const std::string& event, const client::Data* data,
                      double receivedSeconds, const std::string& acquisition, const std::string& elementType)
{
    db::Sample s;
    s.pv = pv.name;
    s.protocol = pv.protocol;
    s.archiver = config.name;
    s.event = event;
    s.acquisition = acquisition;
    s.receivedMs = static_cast<int64_t>(std::floor(receivedSeconds * 1000.0));
    const double whole = std::floor(receivedSeconds);
    s.time = static_cast<int64_t>(whole) * 1000000000LL +
             static_cast<int64_t>(std::llround((receivedSeconds - whole) * 1e9)) % 1000000000;
    if(data != 0 && data->time.secondsPastEpoch > 0)
    {
        s.time = static_cast<int64_t>(data->time.secondsPastEpoch) * 1000000000LL + data->time.nanoseconds;
        s.iocTime = true;
    }
    if(data == 0)
        return s;
    const bool hasStructure = !data->structure.empty();
    const bool storeStructure = hasStructure && (pv.store == "structure" || (pv.store == "auto" && data->value.empty()));
    const client::Value& v = data->value;
    switch(v.kind())
    {
    case client::Value::NUMBER:
        s.kind = db::Sample::NUMBER;
        s.numbers = v.numbers();
        s.array = v.size() != 1;
        s.elementType = elementType;
        break;
    case client::Value::STRING:
        s.kind = db::Sample::STRING;
        s.strings = v.strings();
        s.array = v.size() != 1;
        break;
    case client::Value::ENUM:
        s.kind = db::Sample::ENUM;
        s.enumIndex = v.index();
        s.enumChoice = v.toString();
        break;
    default:
        break;
    }
    if(storeStructure)
        s.structureJson = data->structure.toJson();
    if(hasStructure)
        s.typeId = data->structure.typeId();
    s.hasAlarm = true;
    s.severity = data->alarm.severity;
    s.status = data->alarm.status;
    s.message = data->alarm.message;
    return s;
}

std::string makeDocument(const Config& config, const PVConfig& pv, const std::string& event,
                         const client::Data* data, double receivedSeconds, const std::string& acquisition)
{
    return db::encodeDocument(makeSample(config, pv, event, data, receivedSeconds, acquisition));
}

// ===========================================================================
// Archiver
// ===========================================================================

/**
 * @brief One archived PV: its configuration, client channel and monitor,
 *        connection state and the last value (for deadbands and scans).
 */
struct Archiver::Channel
{
    PVConfig pv;
    std::shared_ptr<client::Channel> channel;
    std::shared_ptr<client::Subscription> subscription;
    std::atomic<bool> connected;
    bool hasLast;
    double lastValue;
    int lastSeverity;
    double nextScan;
    std::string elementType;            ///< native element type code (under mutex_)
    /** @brief Not connected, no value yet. */
    Channel() : pv(), channel(), subscription(), connected(false), hasLast(false), lastValue(0),
                lastSeverity(0), nextScan(0), elementType() {}
};

/**
 * @brief An archiver with `config`, writing to `storage`, reading PVs through a
 *        client context with `clientConfig`.
 */
Archiver::Archiver(const Config& config, std::unique_ptr<Storage> storage, const client::Config& clientConfig)
    : config_(config), storage_(std::move(storage)), context_(new client::Context(clientConfig)), channels_(),
      mutex_(), queue_(), stats_(), spoolSequence_(0), spoolCount_(0), running_(false), writerStop_(false),
      writer_(), scanner_()
{
    stats_ = Statistics();     // all counters zero
    stats_.channels = config_.pvs.size();
    for(std::size_t i = 0; i < config_.pvs.size(); ++i)
    {
        std::unique_ptr<Channel> ch(new Channel());
        ch->pv = config_.pvs[i];
        channels_.push_back(std::move(ch));
    }
}

/** @brief Stops the archiver. */
Archiver::~Archiver()
{
    stop();
}

/**
 * @brief For each PV: a channel, a connection callback (a "connected" or
 *        "disconnected" event is archived too, so gaps in the data can be
 *        explained) and, for monitored PVs, a subscription.
 *
 * Then the three threads: writer, scanner and, for chunk storage, the stage
 * mover.
 */
void Archiver::start()
{
    if(running_.exchange(true))
        return;
    std::string error;
    makeDirectories(config_.storage.spoolDirectory, error);
    /* The highest spool number left by an earlier run, so new files sort after it. */
    const std::vector<std::string> left = spoolFiles();
    if(!left.empty())
        spoolSequence_ = std::strtoull(left.back().c_str() + left.back().rfind("spool-") + 6, 0, 10);
    spoolCount_ = left.size();
    writerStop_.store(false);

    for(std::size_t i = 0; i < channels_.size(); ++i)
    {
        Channel* ch = channels_[i].get();
        ch->channel = context_->channel(ch->pv.protocol + "://" + ch->pv.name);
        ch->channel->onConnection([this, ch](bool up)
        {
            if(ch->connected.exchange(up) == up)
                return;
            /* Callbacks run outside the client's lock: asking the type is safe. */
            const std::string type = up ? db::elementTypeOf(ch->channel->nativeType()) : std::string();
            {
                std::lock_guard<std::mutex> lock(mutex_);
                stats_.connected += up ? 1 : -1;
                ch->hasLast = false;                // the first reading after a connect is stored
                if(up)
                    ch->elementType = type;
            }
            enqueue(makeSample(config_, ch->pv, up ? "connected" : "disconnected", 0, wallClock()));
        });
        if(ch->pv.mode == "monitor" || ch->pv.mode == "both")
        {
            /* pvAccess: ask the IOC to queue updates rather than merge them
             * (CA ignores the option). */
            client::MonitorOptions options;
            options.queueSize = static_cast<unsigned>(ch->pv.queueSize);
            ch->subscription = ch->channel->monitor(client::kEventValue | client::kEventAlarm,
                                                    [this, ch](const client::Data& d) { onReading(*ch, d, "monitor"); },
                                                    options);
        }
        ch->nextScan = steadyClock();
    }
    writer_ = std::thread([this]() { writerLoop(); });
    scanner_ = std::thread([this]() { scanLoop(); });
    if(config_.storage.type == "chunks")
        mover_ = std::thread([this]() { moverLoop(); });
}

/**
 * @brief The stage mover (EPICS Archiver Appliance "ETL"): moves ended
 *        partitions to the next stage and applies retention, with a store
 *        object of its own, so the writer is never held up by a move.
 */
void Archiver::moverLoop()
{
    std::string error;
    std::unique_ptr<db::IArchiveStore> store = db::createStore(storeConfig(config_.storage, "chunks"), error);
    double next = 0;
    while(running_.load())
    {
        if(store && steadyClock() >= next)
        {
            std::string report;
            const bool ok = store->maintain(db::nowNs(), report, error);
            std::lock_guard<std::mutex> lock(mutex_);
            if(!ok)
                stats_.lastError = "stage mover: " + error;
            else if(!report.empty())
                stats_.lastMove = report;
            next = steadyClock() + 10.0;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
}

/**
 * @brief Order: stop producing (scanner, mover, channels), then let the writer
 *        store or spool what is still queued.
 */
void Archiver::stop()
{
    if(!running_.exchange(false))
        return;
    if(scanner_.joinable())
        scanner_.join();
    if(mover_.joinable())
        mover_.join();
    for(std::size_t i = 0; i < channels_.size(); ++i)
        if(channels_[i]->subscription)
            channels_[i]->subscription->cancel();
    context_->close();                      // no more callbacks
    writerStop_.store(true);
    if(writer_.joinable())
        writer_.join();                     // stores (or spools) what is left
}

/** @brief A copy of the counters. */
Statistics Archiver::statistics() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    Statistics s = stats_;
    s.queued = queue_.size();
    s.spoolFiles = spoolFiles().size();
    return s;
}

/**
 * @brief A bounded queue: if the writer cannot keep up and the queue is full,
 *        the oldest document is dropped and counted, rather than memory growing
 *        until the process dies.
 */
void Archiver::enqueue(db::Sample&& sample)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if(queue_.size() >= config_.storage.maxQueue)
    {
        queue_.pop_front();
        ++stats_.dropped;
    }
    queue_.push_back(std::move(sample));
}

/** @brief Called on a client task for every monitor update or scan reading. */
void Archiver::onReading(Channel& ch, const client::Data& d, const std::string& acquisition)
{
    const double received = wallClock();
    std::string elementType;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++stats_.received;
        if(d.overrun)
            ++stats_.overruns;              // the IOC merged updates before this one
        if(d.value.kind() == client::Value::NUMBER && d.value.size() == 1)
        {
            const double v = d.value.toDouble();
            // In mode "both" the scan reading is the regular baseline: the
            // deadband filters only the monitor updates.
            const bool baseline = ch.pv.mode == "both" && acquisition == "scan";
            if(!baseline && ch.pv.deadband > 0 && ch.hasLast && d.alarm.severity == ch.lastSeverity &&
               std::fabs(v - ch.lastValue) < ch.pv.deadband)
            {
                ++stats_.filtered;
                return;
            }
            ch.lastValue = v;
        }
        ch.lastSeverity = d.alarm.severity;
        ch.hasLast = true;
        elementType = ch.elementType;
    }
    enqueue(makeSample(config_, ch.pv, "value", &d, received, acquisition, elementType));
}

/**
 * @brief Wakes every 10 ms and starts a get for each scanned PV whose time has
 *        come.
 *
 * The get is asynchronous: its result arrives later in onReading().
 */
void Archiver::scanLoop()
{
    while(running_.load())
    {
        const double t = steadyClock();
        for(std::size_t i = 0; i < channels_.size(); ++i)
        {
            Channel* ch = channels_[i].get();
            if((ch->pv.mode != "scan" && ch->pv.mode != "both") || t < ch->nextScan)
                continue;
            ch->nextScan += ch->pv.period;
            if(ch->nextScan < t)
                ch->nextScan = t + ch->pv.period;  // fell behind: do not burst
            if(ch->connected.load())
                ch->channel->get([this, ch](const client::Status& s, const client::Data& d)
                {
                    if(s.ok)
                        onReading(*ch, d, "scan");
                });
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

/**
 * @brief Takes a batch from the queue when batch_size documents are waiting or
 *        flush_seconds have passed, whichever comes first, and stores it.
 *
 * Batches keep database round trips few; the flush time bounds how old data can
 * be before it is stored.
 */
void Archiver::writerLoop()
{
    double lastFlush = steadyClock();
    double nextReplay = 0;
    while(true)
    {
        const bool stopping = writerStop_.load();
        std::vector<db::Sample> batch;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const bool due = queue_.size() >= config_.storage.batchSize ||
                             steadyClock() - lastFlush >= config_.storage.flushSeconds || stopping;
            if(due && !queue_.empty())
            {
                const std::size_t n = std::min(queue_.size(), config_.storage.batchSize);
                batch.assign(std::make_move_iterator(queue_.begin()), std::make_move_iterator(queue_.begin() + n));
                queue_.erase(queue_.begin(), queue_.begin() + n);
            }
        }
        if(!batch.empty())
        {
            if(spoolCount_ > 0)
                spool(batch);                       // behind what is already spooled: order kept
            else if(!flushBatch(batch))
                nextReplay = steadyClock() + 1.0;   // storage down: retry in a second
            lastFlush = steadyClock();
        }
        else if(steadyClock() - lastFlush >= config_.storage.flushSeconds)
            lastFlush = steadyClock();
        if(spoolCount_ > 0 && steadyClock() >= nextReplay)
        {
            if(!replaySpool())
                nextReplay = steadyClock() + 1.0;
        }
        if(stopping)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if(queue_.empty())
                break;
            continue;
        }
        if(batch.empty())
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

/**
 * @brief Write one batch to the storage; a failure spools it to disk for later
 *        replay.
 *
 * @return true when it was stored
 */
bool Archiver::flushBatch(std::vector<db::Sample>& batch)
{
    std::string error;
    const double t0 = steadyClock();
    const bool ok = storage_ && storage_->writeSamples(batch, error);
    const double spent = steadyClock() - t0;
    if(ok)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stats_.stored += batch.size();
        stats_.writeSeconds += spent;
        return true;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++stats_.storageErrors;
        stats_.lastError = error;
    }
    spool(batch);
    return false;
}

/** @brief The spool files waiting for replay, oldest first. */
std::vector<std::string> Archiver::spoolFiles() const
{
    std::vector<std::string> files;
    DIR* d = ::opendir(config_.storage.spoolDirectory.c_str());
    if(d == 0)
        return files;
    while(dirent* e = ::readdir(d))
    {
        const std::string n = e->d_name;
        if(n.compare(0, 6, "spool-") == 0 && n.size() > 12 && n.compare(n.size() - 6, 6, ".jsonl") == 0)
            files.push_back(config_.storage.spoolDirectory + "/" + n);
    }
    ::closedir(d);
    std::sort(files.begin(), files.end());   // zero-padded numbers: oldest first
    return files;
}

/**
 * @brief The spool: a directory of numbered files, one per failed batch.
 *
 * While any file is waiting, new batches are spooled behind it, so documents
 * reach the database in the order they were received.
 */
void Archiver::spool(const std::vector<db::Sample>& samples)
{
    /* The spool is text: archive documents, replayed with Storage::write. */
    std::vector<std::string> batch;
    batch.reserve(samples.size());
    for(std::size_t i = 0; i < samples.size(); ++i)
        batch.push_back(db::encodeDocument(samples[i]));
    std::string error;
    if(!makeDirectories(config_.storage.spoolDirectory, error))
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stats_.dropped += batch.size();
        stats_.lastError = error;
        return;
    }
    /* Keep the spool within max_spool_mb: drop the oldest files. */
    std::vector<std::string> files = spoolFiles();
    uint64_t total = 0;
    for(std::size_t i = 0; i < files.size(); ++i)
    {
        struct stat st;
        if(::stat(files[i].c_str(), &st) == 0)
            total += static_cast<uint64_t>(st.st_size);
    }
    std::size_t batchBytes = 0;
    for(std::size_t i = 0; i < batch.size(); ++i)
        batchBytes += batch[i].size() + 1;
    const uint64_t limit = static_cast<uint64_t>(config_.storage.maxSpoolMegabytes * 1024 * 1024);
    for(std::size_t i = 0; i < files.size() && total + batchBytes > limit; ++i)
    {
        std::ifstream in(files[i].c_str());
        std::string line;
        uint64_t lines = 0;
        while(std::getline(in, line))
            ++lines;
        struct stat st;
        if(::stat(files[i].c_str(), &st) == 0)
            total -= static_cast<uint64_t>(st.st_size);
        ::unlink(files[i].c_str());
        if(spoolCount_ > 0)
            --spoolCount_;
        std::lock_guard<std::mutex> lock(mutex_);
        stats_.dropped += lines;
    }
    char name[64];
    std::snprintf(name, sizeof name, "/spool-%012llu.jsonl", static_cast<unsigned long long>(++spoolSequence_));
    if(appendLines(config_.storage.spoolDirectory + name, batch, 0, batch.size(), error))
    {
        ++spoolCount_;
        std::lock_guard<std::mutex> lock(mutex_);
        stats_.spooled += batch.size();
    }
    else
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stats_.dropped += batch.size();
        stats_.lastError = error;
    }
}

bool Archiver::replaySpool()
{
    const std::vector<std::string> files = spoolFiles();
    spoolCount_ = files.size();
    if(files.empty())
        return true;
    /* One file per call, so new readings are not held up for long. */
    const std::string& path = files.front();
    std::vector<std::string> lines;
    {
        std::ifstream in(path.c_str());
        std::string line;
        while(std::getline(in, line))
            if(!line.empty())
                lines.push_back(line);
    }
    std::size_t done = 0;
    std::string error;
    while(done < lines.size())
    {
        const std::size_t n = std::min(lines.size() - done, config_.storage.batchSize);
        std::vector<std::string> chunk(lines.begin() + done, lines.begin() + done + n);
        if(!storage_ || !storage_->write(chunk, error))
            break;
        done += n;
        std::lock_guard<std::mutex> lock(mutex_);
        stats_.replayed += n;
    }
    if(done == lines.size())
    {
        ::unlink(path.c_str());
        --spoolCount_;
        return true;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++stats_.storageErrors;
        stats_.lastError = error;
    }
    if(done > 0)
    {
        /* Keep only what was not stored, so nothing is stored twice. */
        const std::string tmp = path + ".tmp";
        std::string werr;
        ::unlink(tmp.c_str());
        if(appendLines(tmp, lines, done, lines.size(), werr))
            ::rename(tmp.c_str(), path.c_str());
    }
    return false;
}

} // namespace archiver
} // namespace paras
