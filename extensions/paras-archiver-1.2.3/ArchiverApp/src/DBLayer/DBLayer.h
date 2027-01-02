/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DBLayer.h
 * @brief PARAS DBLayer: the database abstraction layer of the PARAS archiver.
 *
 * The DBLayer is to databases what OSAL is to operating systems: everything
 * above it (the archiver's writer, the retrieval CLI, the MASAR RPC service,
 * the Python and Qt snapshot tools) uses only this header. Each database has
 * its own folder with one implementation of IArchiveStore; which ones are
 * built is chosen at build time (ARCHIVER_DB_* in the Makefile) and which
 * one is used at run time (storage.type in the configuration).
 *
 *   DBLayer/
 *     DBLayer.h            this API: Sample, Snapshot, IArchiveStore, createStore()
 *     DBSample.cpp         Sample <-> archive document (the JSON text the archiver
 *                          writes, spools and replays), time helpers
 *     DBFactory.cpp        createStore(): backend by name, build-time selection
 *     Common/              DBCrypto (MD5, SHA-256, HMAC, PBKDF2, base64), DBUri
 *     Files/               JSON-lines files (no database; tests, small sites)
 *     PostgreSQL/          PostgreSQL 10+ (own wire-protocol client, no libpq)
 *     Redis/               Redis 6+ streams (own RESP client, no hiredis)
 *     Mongo/               MongoDB 5+ (mongocxx driver)
 *     Chunks/              binary chunk files per PV and time partition, in
 *                          stages (fast disk -> SSD -> ...), with a mover and
 *                          retention: full-rate waveforms, NumPy-readable
 *
 * Network backends talk through the OSAL socket API (OSAL/OSALSocket.h), so
 * they build wherever PARAS has an OSAL; they need no client library.
 *
 * Every backend stores every kind of PV the archiver reads: numeric scalars,
 * numeric arrays (waveforms) natively (PostgreSQL float8[], Redis binary
 * little-endian float64, MongoDB BSON array), strings and string arrays,
 * enums (index and state), alarm, time stamp, connection events, and the
 * complete pvAccess structure where the PV's "store" asks for it. The HDF5
 * waveform file of hybrid storage remains supported for reading and writing
 * (Archiver/HDF5Storage.cpp); with a database backend it is no longer needed.
 *
 * Thread safety: one store object is used by one task at a time (the
 * archiver's writer, one RPC call, one CLI command). Create one per task.
 */
#ifndef PARAS_DBLAYER_H
#define PARAS_DBLAYER_H

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace paras {
namespace db {

/**
 * @brief Nanoseconds since 1970-01-01 UTC.
 *
 * EPICS time stamps are kept to the ns.
 */
typedef int64_t TimeNs;
const TimeNs kTimeMin = INT64_MIN;
const TimeNs kTimeMax = INT64_MAX;

/* ---- One archived event ---------------------------------------------------- */
/**
 * @brief One archived event of one PV: value (number, string, enum or array),
 *        alarm, time and where it came from.
 */
struct Sample
{
    /** @brief What the value is. */
    enum Kind { NONE, NUMBER, STRING, ENUM };

    std::string pv;
    std::string protocol;        ///< "pva" or "ca"
    std::string archiver;        ///< name of the archiver that stored it
    std::string event;           ///< "value", "connected" or "disconnected"
    std::string acquisition;     ///< "monitor", "scan" or "" (connection events)
    TimeNs time;                 ///< EPICS time stamp (or the archiver's clock, see iocTime)
    bool iocTime;                ///< true: time came from the IOC
    int64_t receivedMs;          ///< archiver's clock when it arrived

    Kind kind;
    bool array;                  ///< the value was an array (a waveform when NUMBER)
    std::vector<double> numbers; ///< NUMBER (NaN for a non-finite element)
    std::string elementType;     ///< NUMBER: the IOC's element type, kept by stores that store binary:
                                 /**
                                  * @brief "f64" "f32" "i64" "i32" "i16" "i8"
                                  *        "u64" "u32" "u16" "u8"; "" = not
                                  *        known (f64)
                                  */
    std::vector<std::string> strings;  ///< STRING
    int enumIndex;               ///< ENUM
    std::string enumChoice;      ///< ENUM

    bool hasAlarm;
    int severity;
    int status;
    std::string message;
    std::string typeId;          ///< pvAccess type ID ("epics:nt/NTScalar:1.0")
    std::string structureJson;   ///< complete pvAccess value as JSON, "" if not stored
    std::string waveformRefJson; ///< hybrid storage: reference to the HDF5 row, "" if none

    /** @brief An empty "value" event. */
    Sample()
        : pv(), protocol(), archiver(), event("value"), acquisition(), time(0), iocTime(false), receivedMs(0),
          kind(NONE), array(false), numbers(), elementType(), strings(), enumIndex(0), enumChoice(), hasAlarm(false),
          severity(0), status(0), message(), typeId(), structureJson(), waveformRefJson() {}

    /** @brief True for a value event (not connect/disconnect). */
    bool isValue() const { return event == "value"; }
    /** @brief True for a numeric array. */
    bool isWaveform() const { return kind == NUMBER && array; }
    /** @brief Number of elements of the value (0 without a value). */
    std::size_t count() const;
    /**
     * @brief The value alone as JSON: 12.5, [1,2,3], "text", ["a","b"],
     *        {"index":1,"choice":"On"}, null.
     */
    std::string valueJson() const;
    /**
     * @brief Set the value from its JSON form (the inverse of valueJson()).
     */
    bool setValueJson(const std::string& json, std::string& error);
};

/**
 * @brief Element type code ("f32", ...) of a CA native type ("DBF_FLOAT") or a
 *        pvAccess field type ("float[]", "double", "int16[]"); "" if not
 *        numeric.
 */
std::string elementTypeOf(const std::string& nativeType);
/** @brief Bytes per element of a code (0 if unknown). */
std::size_t elementSize(const std::string& code);

/**
 * @brief The archive document (MongoDB extended JSON, one line) of a sample:
 *        the text the archiver writes, spools and replays (see Archiver.h).
 */
std::string encodeDocument(const Sample& sample);
/**
 * @brief Read an archive document.
 *
 * Also accepts MongoDB canonical/relaxed extended JSON ({"$numberDouble":
 * "..."}, {"$date": "ISO"}), as mongocxx returns it.
 */
bool decodeDocument(const std::string& json, Sample& sample, std::string& error);

/* ---- Time helpers ------------------------------------------------------------ */
TimeNs nowNs();
/**
 * @brief "2026-12-06T08:15:30.25Z", "2026-12-06 13:45:30" (UTC unless an offset
 *        is given: +05:30), "now", "now-10m", "-3600" (seconds before now), or
 *        seconds since 1970 ("1765000000.5").
 */
bool parseTime(const std::string& text, TimeNs& out, std::string& error);
/** @brief ISO 8601 UTC with nanoseconds: "2026-12-06T08:15:30.250000000Z". */
std::string formatTime(TimeNs t);

// ---- MASAR-style snapshots ----
/**
 * @brief What identifies a snapshot: id, name, comment, author, creation time
 *        and the time it shows.
 */
struct SnapshotInfo
{
    std::string id;              ///< unique, chosen by the store when empty on save
    std::string name;            ///< the configuration / group it was taken of
    std::string comment;
    std::string author;
    TimeNs created;              ///< when it was saved
    TimeNs at;                   ///< the archive time the values belong to
    std::size_t count;           ///< number of PVs
    /** @brief An empty snapshot description. */
    SnapshotInfo() : id(), name(), comment(), author(), created(0), at(0), count(0) {}
};

/** @brief A MASAR snapshot: its description and one value per PV. */
struct Snapshot
{
    SnapshotInfo info;
    std::vector<Sample> values;  ///< one per PV: the last value at or before info.at
    /**
     * @brief Missing PVs (never archived before `at`) are listed, not invented.
     */
    std::vector<std::string> missing;
};

std::string encodeSnapshot(const Snapshot& snapshot);
bool decodeSnapshot(const std::string& json, Snapshot& snapshot, std::string& error);

/* ---- Queries --------------------------------------------------------------------- */
/** @brief A history query: PV, time range, how many, values only. */
struct HistoryQuery
{
    std::string pv;
    TimeNs start;                ///< inclusive
    TimeNs end;                  ///< inclusive
    std::size_t limit;           ///< most samples returned (oldest first); 0: no limit
    bool valuesOnly;             ///< skip connection events
    /** @brief All time, at most 10000 events, every kind. */
    HistoryQuery() : pv(), start(kTimeMin), end(kTimeMax), limit(10000), valuesOnly(false) {}
};

/* ---- The store ---------------------------------------------------------------------- */
/**
 * @brief An archive database: writes samples, answers history and value-at-time
 *        queries, and keeps MASAR snapshots.
 *
 * One implementation per backend (files, PostgreSQL, Redis, MongoDB, chunks).
 */
class IArchiveStore
{
public:
    /** @brief Closes the connection. */
    virtual ~IArchiveStore() {}

    /**
     * @brief "PostgreSQL paras@localhost:5432/paras_archive table samples", ...
     */
    virtual std::string describe() const = 0;

    /* -- Writing -- */
    /**
     * @brief Store a batch completely or report failure (the archiver then
     *        spools and replays it).
     *
     * A batch that failed part-way may be stored twice in part; queries return
     * such duplicates once (same PV, time and event).
     */
    virtual bool write(const std::vector<Sample>& batch, std::string& error) = 0;
    /**
     * @brief The same for archive documents (Archiver.h); the default decodes
     *        them.
     *
     * A document that cannot be decoded is skipped (it never could be stored).
     */
    virtual bool writeDocuments(const std::vector<std::string>& documents, std::string& error);

    /* -- Reading -- */
    /**
     * @brief Every PV the archive holds.
     *
     * @return false with `error` when the store cannot be read
     */
    virtual bool listPVs(std::vector<std::string>& pvs, std::string& error) = 0;
    /** @brief Events of one PV in [start, end], oldest first. */
    virtual bool history(const HistoryQuery& query, std::vector<Sample>& out, std::string& error) = 0;
    /**
     * @brief The last value (event "value") of `pv` at or before `at`.
     *        found=false if there is none.
     */
    virtual bool latest(const std::string& pv, TimeNs at, Sample& out, bool& found, std::string& error) = 0;
    /**
     * @brief latest() for several PVs: the MASAR "machine snapshot from the
     *        archive".
     */
    virtual bool valuesAt(const std::vector<std::string>& pvs, TimeNs at, Snapshot& out, std::string& error);

    /* -- Snapshots (MASAR events) -- */
    /**
     * @brief Store a snapshot; an empty info.id gets a new id (returned in
     *        `id`).
     *
     * Snapshots are records: an id that exists already is refused.
     */
    virtual bool saveSnapshot(const Snapshot& snapshot, std::string& id, std::string& error) = 0;
    /** @brief Newest first; `name` filters by name ("" = all). */
    virtual bool listSnapshots(const std::string& name, std::vector<SnapshotInfo>& out, std::string& error) = 0;
    /** @brief The snapshot `id`; found=false if there is none. */
    virtual bool loadSnapshot(const std::string& id, Snapshot& out, bool& found, std::string& error) = 0;

    /* -- Housekeeping -- */
    /**
     * @brief Move data between stages and apply retention (the "chunks" store;
     *        a no-op elsewhere).
     *
     * Run from its own task with its own store object (the archiver's
     * stage-mover thread); `report` says what was done.
     */
    virtual bool maintain(TimeNs now, std::string& report, std::string& error)
    {
        (void)now; report.clear(); (void)error;
        return true;
    }
};

/* ---- Configuration and factory ------------------------------------------------------ */
/**
 * @brief One storage stage of the "chunks" store (as the EPICS Archiver
 *        Appliance's short/medium/long-term stores): data is written to the
 *        first stage and moved to the next when its partition has ended.
 */
struct StageConfig
{
    std::string name;            ///< "sts", "mts", ... (for messages)
    std::string directory;
    std::string partition;       ///< "hour", "day", "month" or "none" (one partition: runs)
    double retentionDays;        ///< delete partitions older than this (0: keep); last stage typically
    /** @brief A stage keeping hourly partitions for ever. */
    StageConfig() : name(), directory(), partition("hour"), retentionDays(0) {}
};

/**
 * @brief Where and how a store keeps its data: type, URI, names, timeouts and
 *        the chunk stages.
 */
struct StoreConfig
{
    std::string type;            ///< "files", "postgresql", "redis", "mongodb"
    std::string uri;             ///< postgresql://user[:password]\@host[:port]/db, redis://[user[:password]@]host[:port][/db],
                                 /** @brief mongodb://host:27017 */
    std::string password;        ///< overrides a password in the URI (or PGPASSWORD / REDISCLI_AUTH)
    std::string database;        ///< mongodb: database
    std::string collection;      ///< mongodb: collection; postgresql: table
    std::string prefix;          ///< redis: key prefix ("paras" -> paras:s:\<pv>, paras:pvs, ...)
    std::string directory;       ///< files: directory of daily .jsonl files
    double timeoutSeconds;       ///< network: connect and reply timeout
    uint64_t maxLength;          ///< redis: approximate maximum entries per PV stream (0: unlimited)
    bool timescale;              ///< postgresql: make the table a TimescaleDB hypertable if the extension exists
    std::vector<StageConfig> stages;  ///< chunks: the stages, first = written
    std::string catalog;         ///< chunks: snapshots and run catalogue (default \<last stage>/catalog)
    double moveGraceSeconds;     ///< chunks: a partition is moved this long after it ended
    bool fsync;                  ///< chunks: fsync every batch (default: flush only)
    /** @brief The defaults: files in ./archive, database paras_archive. */
    StoreConfig()
        : type("files"), uri(), password(), database("paras_archive"), collection("samples"), prefix("paras"),
          directory("archive"),
          timeoutSeconds(10.0), maxLength(0), timescale(false), stages(), catalog(), moveGraceSeconds(120.0),
          fsync(false) {}
};

/**
 * @brief Create a store; null with `error` when the type is unknown, the
 *        backend was not built in, or the configuration is invalid.
 *
 * Network stores connect on first use (and reconnect after a failure), so a
 * database that is down at start-up does not stop the archiver: it spools until
 * it comes back.
 */
std::unique_ptr<IArchiveStore> createStore(const StoreConfig& config, std::string& error);

/** @brief Backends built into this program ("files", "postgresql", ...). */
std::vector<std::string> availableBackends();
bool backendAvailable(const std::string& type);

/**
 * @brief Backend constructors (DBFactory.cpp calls the ones that are built).
 */
std::unique_ptr<IArchiveStore> createFileStore(const StoreConfig& config, std::string& error);
std::unique_ptr<IArchiveStore> createPostgresStore(const StoreConfig& config, std::string& error);
std::unique_ptr<IArchiveStore> createRedisStore(const StoreConfig& config, std::string& error);
std::unique_ptr<IArchiveStore> createMongoStore(const StoreConfig& config, std::string& error);
std::unique_ptr<IArchiveStore> createChunkStore(const StoreConfig& config, std::string& error);

/* ---- Shared helpers for backends -------------------------------------------------- */
/**
 * @brief Remove duplicates (same time, event and value text) from a sorted
 *        list.
 */
void removeDuplicates(std::vector<Sample>& samples);
/**
 * @brief A new snapshot id: time-ordered and unique
 *        ("20261206T081530Z-3fa9c2").
 */
std::string newSnapshotId(TimeNs created);

} // namespace db
} // namespace paras

#endif
