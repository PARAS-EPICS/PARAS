/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file Archiver.h
 * @brief PARAS data archiver: logs PVs over Channel Access or pvAccess (chosen
 *        per PV) to a database through the DBLayer (PostgreSQL, Redis, MongoDB,
 *        files; DBLayer/DBLayer.h), using the PARAS client core.
 *
 * Every archived event is one document in MongoDB extended JSON:
 *
 *   { "t": {"$date": {"$numberLong": "\<ms since 1970>"}},   EPICS time stamp
 *     "nsec": \<nanoseconds of the second>,                  full precision
 *     "meta": {"pv": "...", "protocol": "pva", "archiver": "..."},
 *     "event": "value" | "connected" | "disconnected",
 *     "acquisition": "monitor" | "scan" (value readings),
 *     "waveform": {file, group, dataset, row, points, ...}  hybrid storage with
 *                 waveform_references: replaces "value" and "structure" of a numeric array
 *     "value": \<number | string | array | {"index": i, "choice": "..."}>,
 *     "structure": \<the complete pvAccess value, when stored>,
 *     "type": "epics:nt/NTScalar:1.0",
 *     "severity": 0, "status": 0, "message": "NO_ALARM",
 *     "received": {"$date": ...},                            archiver's clock
 *     "time_source": "ioc" | "received" }                   received: no IOC time
 *
 * The same text is what the file storage writes and the spool keeps, so a
 * file archive or a spool can be loaded into MongoDB unchanged.
 *
 * Storage writes happen on one writer task in batches (batch_size documents
 * or flush_seconds, whichever comes first). A batch that cannot be stored is
 * written to the spool directory and replayed, oldest first, once the
 * storage accepts writes again; while anything is spooled, new batches are
 * spooled behind it, so documents reach the storage in the order they were
 * received. Nothing is lost while the spool has room.
 */
#ifndef PARAS_ARCHIVER_H
#define PARAS_ARCHIVER_H

#include "ParasClient.h"
#include "DBLayer.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace paras {
namespace archiver {

/**
 * @brief One PV to archive, from the "pvs" list of the configuration file.
 *   monitor  store every change the IOC sends (subscription)
 *   scan     read the PV every `period` seconds (a get), changed or not
 *   both     a monitor plus a periodic baseline reading
 * deadband: for a noisy number, a change smaller than this is not stored
 * (a change of alarm severity is always stored).
 */
struct PVConfig
{
    std::string name;
    std::string protocol;      ///< "ca" or "pva" (default: the file's default_protocol)
    std::string mode;          ///< "monitor" (every change) or "scan" (every period)
    double period;             ///< scan: seconds between readings
    double deadband;           ///< numeric scalars: smallest change stored (0: every change)
    std::string store;         ///< "auto", "value" or "structure"
    double queueSize;          ///< pvAccess monitor queue asked of the IOC (record[queueSize]);
                               /**
                                * @brief -1: the file's default_queue_size; 0:
                                *        the server's default
                                */
    PVConfig() : protocol(), mode("monitor"), period(1.0), deadband(0.0), store("auto"), queueSize(-1) {}
};

/**
 * @brief Where and how documents are stored: the backend (type) with its
 *        connection settings, plus the writer's batching, queue and spool
 *        limits.
 */
struct StorageConfig
{
    std::string type;          ///< "files", "postgresql", "redis", "mongodb" or "hybrid" (DBLayer backends)
    std::string uri;           ///< mongodb://host:27017, postgresql://user@host/db, redis://host:6379/0
    std::string password;      ///< database password (overrides one in the URI; PGPASSWORD / REDISCLI_AUTH)
    std::string database;      ///< mongodb: database (postgresql: when the URI has none)
    std::string collection;    ///< mongodb: collection; postgresql: table (key "table" is the same)
    std::string prefix;        ///< redis: key prefix
    std::string directory;     ///< files: where daily .jsonl files go
    std::string metadata;      ///< hybrid: where everything but numeric waveforms goes ("mongodb", "postgresql", ...)
    std::string waveformFile;  ///< hybrid: HDF5 file containing numeric waveform datasets
    bool waveformReferences;   ///< hybrid: also send a reference document per waveform to the metadata store
    double timeoutSeconds;     ///< postgresql, redis: connect and reply timeout
    double maxLength;          ///< redis: approximate entries kept per PV (0: all)
    bool timescale;            ///< postgresql: TimescaleDB hypertable when the extension is installed
    std::vector<db::StageConfig> stages;  ///< chunks: storage stages, first = written ("stages" key)
    std::string catalog;       ///< chunks: snapshots (default \<last stage>/catalog)
    std::string runsDirectory; ///< selected runs (ArchiveRuns.h; default \<last stage>/runs, or "runs")
    double moveGraceSeconds;   ///< chunks: move a partition this long after it ended
    bool fsync;                ///< chunks: fsync every batch
    std::string spoolDirectory;
    double maxSpoolMegabytes;
    std::size_t batchSize;
    double flushSeconds;
    std::size_t maxQueue;      ///< documents waiting for the writer; beyond: oldest dropped
    /**
     * @brief The defaults: daily files in ./archive, database paras_archive, a
     *        1 s flush of at most 500 samples, a 1 GiB spool.
     */
    StorageConfig()
        : type("files"), uri(), password(), database("paras_archive"), collection("samples"), prefix("paras"),
          directory("archive"), metadata("mongodb"), waveformFile("waveforms.h5"), waveformReferences(false),
          timeoutSeconds(10.0), maxLength(0), timescale(false), stages(), catalog(), runsDirectory(), moveGraceSeconds(120.0),
          fsync(false), spoolDirectory("spool"), maxSpoolMegabytes(1024.0),
          batchSize(500), flushSeconds(1.0), maxQueue(200000) {}
};

/**
 * @brief The archiver's configuration file: its name, the default protocol and
 *        queue size, the storage, the PVs and the MASAR service.
 */
struct Config
{
    std::string name;          ///< this archiver, stored in every document's meta
    std::string defaultProtocol;
    /**
     * @brief Updates a PARAS (or other pvAccess) IOC may queue per monitor
     *        before it merges them; the archiver keeps every update it
     *        receives, so a queue covers short stalls between IOC and archiver.
     *
     * Default 8.
     */
    double defaultQueueSize;
    StorageConfig storage;
    std::vector<PVConfig> pvs;
    /**
     * @brief "masar" section: retrieval service channel and named PV groups
     *        (MASAR configurations); without groups, the PVs above form "all".
     */
    std::string masarService;
    std::map<std::string, std::vector<std::string> > groups;
    /**
     * @brief Per group (MASAR configuration): its system ("LEHIPA") and
     *        description.
     */
    std::map<std::string, std::pair<std::string, std::string> > groupInfo;
    /** @brief Defaults: name paras-archiver, protocol pva, queue size 8. */
    Config() : name("paras-archiver"), defaultProtocol("pva"), defaultQueueSize(8), storage(), pvs(), masarService("PARAS:ARCHIVE"), groups(), groupInfo() {}
};

/**
 * @brief Reads a configuration file (JSON); false with a message naming the
 *        problem.
 */
bool loadConfig(const std::string& path, Config& config, std::string& error);
bool parseConfig(const std::string& text, Config& config, std::string& error);

/* Where documents go. write() stores a batch completely or not at all. */
/**
 * @brief The interface the writer task uses.
 *
 * Each backend (files, PostgreSQL, Redis, MongoDB, chunks, hybrid) implements
 * write(); "all or nothing" lets the writer spool a failed batch without
 * storing parts of it twice.
 */
class Storage
{
public:
    /** @brief Closes the storage. */
    virtual ~Storage() {}
    /**
     * @brief Store a batch of archive documents completely, or report failure
     *        (nothing stored).
     */
    virtual bool write(const std::vector<std::string>& documents, std::string& error) = 0;
    /**
     * @brief Samples in binary form (no JSON on the way): DBLayer stores take
     *        them directly; the default writes their archive documents.
     */
    virtual bool writeSamples(const std::vector<db::Sample>& samples, std::string& error);
    /** @brief What and where the storage is, for logs. */
    virtual std::string describe() const = 0;
};

/** @brief Daily JSON-lines files, \<directory>/\<YYYY-MM-DD>.jsonl (UTC). */
std::unique_ptr<Storage> makeFileStorage(const std::string& directory);
/**
 * @brief Hybrid storage: numeric waveform arrays in HDF5; scalar/metadata
 *        documents in MongoDB.
 */
std::unique_ptr<Storage> makeHybridStorage(const StorageConfig& config, std::string& error);
/**
 * @brief The same with a given metadata store (tests use file storage in place
 *        of MongoDB).
 */
std::unique_ptr<Storage> makeHybridStorageWith(const StorageConfig& config, std::unique_ptr<Storage> metadata,
                                               std::string& error);
bool hdf5Available();

/**
 * @brief MongoDB (mongocxx); null with `error` when the build has no MongoDB
 *        driver or the database cannot be reached.
 *
 * Creates the collection as a time-series collection (timeField "t", metaField
 * "meta") if it does not exist.
 */
std::unique_ptr<Storage> makeMongoStorage(const StorageConfig& config, std::string& error);
bool mongoAvailable();

/* ---- DBLayer bridges (ArchiverDB.cpp) -------------------------------------------
 * The DBLayer (DBLayer/DBLayer.h) holds the database backends; these connect
 * it to the archiver's configuration and writer. */
/**
 * @brief The DBLayer configuration of backend `type` from the storage section.
 */
db::StoreConfig storeConfig(const StorageConfig& config, const std::string& type);
/**
 * @brief The archiver's writer storage for any configured type (including
 *        hybrid).
 */
std::unique_ptr<Storage> makeStorage(const StorageConfig& config, std::string& error);
/** @brief A writer storage over any DBLayer store. */
std::unique_ptr<Storage> makeDBStorage(std::unique_ptr<db::IArchiveStore> store);
/**
 * @brief The archive for reading (retrieval CLI, MASAR service): the configured
 *        store; for hybrid, the metadata store with the HDF5 waveforms merged
 *        in.
 */
std::unique_ptr<db::IArchiveStore> openArchive(const StorageConfig& config, std::string& error);
/**
 * @brief Hybrid reading (HDF5Storage.cpp): waveform rows from the HDF5 file,
 *        the rest from `metadata`.
 *
 * Null with `error` without HDF5 support.
 */
std::unique_ptr<db::IArchiveStore> makeHybridReader(const StorageConfig& config,
                                                   std::unique_ptr<db::IArchiveStore> metadata, std::string& error);

/** @brief The archived document for one reading (or a connection event). */
std::string makeDocument(const Config& config, const PVConfig& pv, const std::string& event,
                         const client::Data* data, double receivedSeconds,
                         const std::string& acquisition = std::string());
/**
 * @brief The same reading as a DBLayer sample (what the archiver queues; the
 *        document above is its encodeDocument()).
 *
 * `elementType`: the channel's native element type code (db::elementTypeOf),
 * kept by binary stores.
 */
db::Sample makeSample(const Config& config, const PVConfig& pv, const std::string& event, const client::Data* data,
                      double receivedSeconds, const std::string& acquisition = std::string(),
                      const std::string& elementType = std::string());

/**
 * @brief The counters the archiver reports (paras-archiver --stats and its
 *        health check): together they say whether everything received was
 *        stored.
 */
struct Statistics
{
    uint64_t received = 0;         ///< readings from the client
    uint64_t filtered = 0;         ///< skipped by a deadband
    uint64_t stored = 0;           ///< documents accepted by the storage
    uint64_t spooled = 0;          ///< documents written to the spool
    uint64_t replayed = 0;         ///< spooled documents stored later
    uint64_t dropped = 0;          ///< lost: queue or spool full
    uint64_t overruns = 0;         ///< updates the IOC reported merged (monitor queue full there)
    uint64_t storageErrors = 0;    ///< failed batch writes
    std::size_t queued = 0;        ///< waiting for the writer
    std::size_t spoolFiles = 0;
    std::size_t connected = 0;     ///< channels connected
    std::size_t channels = 0;
    std::string lastError;
    std::string lastMove;          ///< chunks: what the stage mover did last ("moved 4 partitions ...")
    double writeSeconds = 0;       ///< time the writer spent in storage writes (load: / elapsed)
};

/**
 * @brief The data path:
 *
 *   PARAS client tasks          archiver                      storage
 *   ------------------          ------------------------      ---------
 *   monitor update / scan  -->  onReading(): deadband,
 *                               makeSample(), enqueue()
 *                               queue_ (under mutex_)
 *                               writerLoop(): batches   -->   write()
 *                                  | failure
 *                                  v
 *                               spool files on disk     -->   replayed later
 *
 * Client callbacks only append to the queue; one writer thread talks to
 * the database, so a slow database never stalls the monitors.
 */
class Archiver
{
public:
    Archiver(const Config& config, std::unique_ptr<Storage> storage,
             const client::Config& clientConfig = client::Config::fromEnvironment());
    ~Archiver();

    void start();
    /**
     * @brief Stops the channels, stores what is queued (or spools it) and
     *        returns.
     */
    void stop();
    Statistics statistics() const;

private:
    struct Channel;
    void enqueue(db::Sample&& sample);
    void onReading(Channel& ch, const client::Data& d, const std::string& acquisition);
    void writerLoop();
    void scanLoop();
    bool flushBatch(std::vector<db::Sample>& batch);
    void spool(const std::vector<db::Sample>& batch);
    bool replaySpool();   ///< false: the storage refused
    std::vector<std::string> spoolFiles() const;

    Config config_;
    std::unique_ptr<Storage> storage_;
    std::unique_ptr<client::Context> context_;
    std::vector<std::unique_ptr<Channel> > channels_;

    mutable std::mutex mutex_;
    std::deque<db::Sample> queue_;      ///< binary: JSON only for the spool
    Statistics stats_;
    uint64_t spoolSequence_;
    std::size_t spoolCount_;          ///< spool files waiting (writer task only)
    std::atomic<bool> running_;
    std::atomic<bool> writerStop_;    ///< set after the client has stopped
    std::thread writer_;
    std::thread scanner_;
    std::thread mover_;               ///< chunks: stage mover (own store object)
    void moverLoop();
};

} // namespace archiver
} // namespace paras

#endif
