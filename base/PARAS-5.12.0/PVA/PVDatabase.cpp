// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVDatabase.cpp
 * @brief All records by name, each with its own lock: withRecord(name, fn) runs
 *        fn with that record locked, the one way code reaches a record's data.
 */
#include "PVDatabase.h"
#include <utility>

/** @brief An empty database with its own mutex. */
PVDatabase::PVDatabase()
    : mutex_(pva::osal::createMutex())
{
}

/** @brief Frees the mutex; the records go with the map. */
PVDatabase::~PVDatabase()
{
    delete mutex_;
    mutex_ = 0;
}


/** @brief Add a record; a second record of the same name is refused. */
bool PVDatabase::add(PVRecord record)
{
    pva::osal::LockGuard lock(*mutex_);

    std::string name = record.name;

    std::map<std::string, PVRecord>::iterator it =
        records.find(resolveLocked(name));

    if(it != records.end())
        return false;

    records.emplace(
        std::move(name),
        std::move(record));

    return true;
}


/**
 * @brief A record name or an alias (alias()) to the record's own name; the
 *        caller holds mutex_.
 *
 * An unknown name comes back unchanged.
 */
const std::string& PVDatabase::resolveLocked(const std::string& name) const
{
    std::map<std::string, std::string>::const_iterator a = aliases.find(name);
    return a == aliases.end() ? name : a->second;
}

/**
 * @brief alias(): a second name for a record.
 *
 * The target must exist, and the name may not be a record or another alias
 * already (EPICS rejects the same).
 */
bool PVDatabase::addAlias(const std::string& alias, const std::string& target)
{
    pva::osal::LockGuard lock(*mutex_);
    if(alias.empty() || records.find(target) == records.end())
        return false;
    if(records.find(alias) != records.end() || aliases.find(alias) != aliases.end())
        return false;
    aliases[alias] = target;
    return true;
}

std::string PVDatabase::canonicalName(const std::string& name) const
{
    pva::osal::LockGuard lock(*mutex_);
    return resolveLocked(name);
}

std::vector<std::string> PVDatabase::aliasNames() const
{
    pva::osal::LockGuard lock(*mutex_);
    std::vector<std::string> result;
    for(std::map<std::string, std::string>::const_iterator it = aliases.begin();
        it != aliases.end(); ++it)
        result.push_back(it->first);
    return result;
}

bool PVDatabase::exists(const std::string& name) const
{
    pva::osal::LockGuard lock(*mutex_);

    return records.find(resolveLocked(name)) != records.end();
}


/**
 * @brief The record with this name or alias.
 *
 * @return null when there is none
 * @warning The pointer stays valid only while the record stays in the database (records are never removed after iocInit); the caller locks the record itself before using it.
 */
PVRecord* PVDatabase::find(const std::string& name)
{
    pva::osal::LockGuard lock(*mutex_);

    std::map<std::string, PVRecord>::iterator it =
        records.find(resolveLocked(name));

    if(it == records.end())
        return 0;

    return &it->second;
}


/**
 * @brief The record with this name or alias, read-only (see the non-const
 *        find()).
 */
const PVRecord* PVDatabase::find(const std::string& name) const
{
    pva::osal::LockGuard lock(*mutex_);

    std::map<std::string, PVRecord>::const_iterator it =
        records.find(resolveLocked(name));

    if(it == records.end())
        return 0;

    return &it->second;
}


/**
 * @brief Run fn with several records locked at once.
 *
 * Locks are taken in name order (so two callers can never deadlock) and
 * released in reverse, also if fn throws.
 */
bool PVDatabase::withRecords(
    const std::vector<std::string>& names,
    const std::function<void(const std::vector<const PVRecord*>&)>& fn) const
{
    std::vector<const PVRecord*> inOrder(names.size(), 0);
    std::map<std::string, const PVRecord*> sorted;   // unique, sorted by name
    {
        pva::osal::LockGuard lock(*mutex_);
        for(std::size_t i = 0; i < names.size(); ++i)
        {
            /* Keyed by the record's own name: a record named twice (by an
             * alias) is locked once. */
            const std::string& own = resolveLocked(names[i]);
            std::map<std::string, PVRecord>::const_iterator it = records.find(own);
            if(it == records.end())
                continue;
            inOrder[i] = &it->second;
            sorted[own] = &it->second;
        }
    }
    /* RAII: every lock taken is released in reverse order when the guard
     * goes out of scope, also if `fn` throws. */
    struct MultiLock
    {
        std::vector<pva::osal::IMutex*> held;
        ~MultiLock()
        {
            for(std::size_t i = held.size(); i > 0; --i)
                held[i - 1]->unlock();
        }
    } guard;
    for(std::map<std::string, const PVRecord*>::const_iterator it = sorted.begin();
        it != sorted.end(); ++it)
    {
        it->second->mutex_->lock();
        guard.held.push_back(it->second->mutex_);
    }
    fn(inOrder);
    return true;
}

/**
 * @brief Run fn with one record locked.
 *
 * The database lock is released before the record's own lock is taken; records
 * are never removed, so the reference stays valid.
 */
bool PVDatabase::withRecord(
    const std::string& name,
    const std::function<void(PVRecord&)>& fn)
{
    PVRecord* record = 0;

    {
        pva::osal::LockGuard lock(*mutex_);

        std::map<std::string, PVRecord>::iterator it =
            records.find(resolveLocked(name));

        if(it == records.end())
            return false;

        /*
         * std::map references remain valid when other records are
         * inserted. Records are not removed from PVDatabase.
         * Release the global database lock before touching the
         * mutable record state.
         */
        record = &it->second;
    }

    pva::osal::LockGuard recordLock(*record->mutex_);
    fn(*record);

    return true;
}


/** @brief The same, read-only. */
bool PVDatabase::withRecord(
    const std::string& name,
    const std::function<void(const PVRecord&)>& fn) const
{
    const PVRecord* record = 0;

    {
        pva::osal::LockGuard lock(*mutex_);

        std::map<std::string, PVRecord>::const_iterator it =
            records.find(resolveLocked(name));

        if(it == records.end())
            return false;

        record = &it->second;
    }

    pva::osal::LockGuard recordLock(*record->mutex_);
    fn(*record);

    return true;
}

uint64_t PVDatabase::nextUpdateSequence()
{
    /* A mutex rather than std::atomic<uint64_t>: 32-bit FreeRTOS targets
     * typically lack lock-free 64-bit atomics (and libatomic). */
    static pva::osal::IMutex* sequenceMutex = pva::osal::createMutex();
    static uint64_t sequence = 0;

    pva::osal::LockGuard lock(*sequenceMutex);
    return ++sequence;
}

std::vector<std::string> PVDatabase::names() const
{
    pva::osal::LockGuard lock(*mutex_);
    std::vector<std::string> result;
    result.reserve(records.size());
    for(std::map<std::string, PVRecord>::const_iterator it = records.begin();
        it != records.end(); ++it)
        result.push_back(it->first);
    return result;
}
