/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PVDatabase.h
 * @brief PVDataBase.h
 *
 * @date Aug 19, 2026
 * @author radhika
 */

#ifndef PVDATABASE_H_
#define PVDATABASE_H_

#include <map>
#include <string>
#include "OSAL/OSALMutex.h"
#include <functional>
#include <vector>
#include <stdint.h>

#include "PVRecord.h"

/**
 * @brief The database of records: name to PVRecord, plus aliases.
 *
 * Filled once at iocInit (add(), addAlias()) and then only looked up: by the
 * protocol servers for each channel, by the IOC for links. Its own mutex guards
 * the map; each record's data is guarded by the record's mutex.
 */
class PVDatabase
{
public:
	PVDatabase();
	~PVDatabase();
    bool add(PVRecord record);

    /** @brief A record name or an alias; see addAlias(). */
    bool exists(const std::string& name) const;
    /**
     * @brief alias(NAME): a second name for a record, accepted by every lookup
     *        below.
     *
     * Fails if the target does not exist or the name is taken.
     */
    bool addAlias(const std::string& alias, const std::string& target);
    /** @brief The record's own name for a record name or an alias. */
    std::string canonicalName(const std::string& name) const;
    /** @brief All aliases, sorted. */
    std::vector<std::string> aliasNames() const;

    /** @brief Names of all records, sorted. */
    std::vector<std::string> names() const;

    PVRecord* find(const std::string& name);

    const PVRecord* find(const std::string& name) const;
    bool get(const std::string& name,
                 PVRecord& record) const;

    // ---- Locking contract for PVRecord: ----
    // `type`, `name`, and `dataType` are set once when a record is
    // added (PVAProject.cpp, at startup, before any client thread
    // exists) and never change afterward. They're safe to read
    // through find()'s returned pointer with no further locking.
    //
    // `scalar` and `value` are live, mutable state shared across
    // connection, scan and I/O threads. `find()` returns a raw
    // pointer after the map lock is released and must therefore
    // not be used for live state access. Use withRecord() instead.
    // withRecord() holds the database lock only long enough to find
    // the stable record object, then releases it and takes the
    // record-local lock for the callback.
    // ------------------------------------------------------------
    bool withRecord(
        const std::string& name,
        const std::function<void(PVRecord&)>& fn);

    bool withRecord(
        const std::string& name,
        const std::function<void(const PVRecord&)>& fn) const;

    /**
     * @brief Return a process-wide, strictly increasing update sequence number.
     *
     * Call it inside a withRecord() callback, at the moment a record value
     * is copied for publication. Copies of one record are serialized by that
     * record's lock, so a larger number always identifies a copy of newer
     * (or identical) record state. Monitor delivery uses this to discard a
     * copy that reaches the network after a newer one, whichever thread
     * published it.
     */
    static uint64_t nextUpdateSequence();

    /**
     * @brief Run `fn` with several records locked together, for a consistent
     *        snapshot (group PVs with +atomic).
     *
     * The locks are taken in sorted name order, the same order every time, so
     * two such calls cannot deadlock; every other path locks one record at a
     * time and never waits for a second, so it cannot deadlock against this
     * either. `fn` gets the records in the order of `names` (0 for a name not
     * in the database).
     */
    bool withRecords(
        const std::vector<std::string>& names,
        const std::function<void(const std::vector<const PVRecord*>&)>& fn) const;

private:

    std::map<std::string, PVRecord> records;
    std::map<std::string, std::string> aliases;   /* alias -> record name */
    const std::string& resolveLocked(const std::string& name) const;

    /**
     * @brief The database mutex protects the record map itself.
     *
     * Each PVRecord has its own mutex for mutable record state. This keeps one
     * slow record/device operation from blocking access to every other PV.
     */
    mutable pva::osal::IMutex* mutex_;
};

#endif
