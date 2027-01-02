// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DBFactory.cpp
 * @brief DBLayer: backend selection.
 *
 * Build time (Makefile, `make archiver-info`):
 *   files        always
 *   postgresql   ARCHIVER_DB_POSTGRES=y (default; no library needed)  -> PARAS_DB_WITH_POSTGRES
 *   redis        ARCHIVER_DB_REDIS=y    (default; no library needed)  -> PARAS_DB_WITH_REDIS
 *   mongodb      ARCHIVER_MONGO=y       (when mongocxx is found)      -> PARAS_WITH_MONGO
 * Run time: StoreConfig::type.
 */
#include "DBLayer.h"

namespace paras {
namespace db {

namespace {

/**
 * @brief The table of storage backends: name and factory function.
 *
 * A backend left out of the build (no MongoDB driver, say) has a stand-in
 * factory that returns an error naming what is missing.
 */
struct Backend
{
    const char* name;
    bool built;
    std::unique_ptr<IArchiveStore> (*create)(const StoreConfig&, std::string&);
    const char* buildSwitch;
};

#ifdef PARAS_DB_WITH_POSTGRES
const bool kPostgres = true;
#else
const bool kPostgres = false;
/** @brief PostgreSQL is not built in: always fails. */
std::unique_ptr<IArchiveStore> createPostgresStoreMissing(const StoreConfig&, std::string&) { return std::unique_ptr<IArchiveStore>(); }
#endif
#ifdef PARAS_DB_WITH_REDIS
const bool kRedis = true;
#else
const bool kRedis = false;
/** @brief Redis is not built in: always fails. */
std::unique_ptr<IArchiveStore> createRedisStoreMissing(const StoreConfig&, std::string&) { return std::unique_ptr<IArchiveStore>(); }
#endif
#ifdef PARAS_WITH_MONGO
const bool kMongo = true;
#else
const bool kMongo = false;
#endif

const Backend kBackends[] = {
    {"files", true, &createFileStore, ""},
    {"chunks", true, &createChunkStore, ""},
#ifdef PARAS_DB_WITH_POSTGRES
    {"postgresql", kPostgres, &createPostgresStore, "ARCHIVER_DB_POSTGRES=y"},
#else
    {"postgresql", kPostgres, &createPostgresStoreMissing, "ARCHIVER_DB_POSTGRES=y"},
#endif
#ifdef PARAS_DB_WITH_REDIS
    {"redis", kRedis, &createRedisStore, "ARCHIVER_DB_REDIS=y"},
#else
    {"redis", kRedis, &createRedisStoreMissing, "ARCHIVER_DB_REDIS=y"},
#endif
    {"mongodb", kMongo, &createMongoStore, "the MongoDB C++ driver (ARCHIVER_MONGO=y)"},
};

} // namespace

/**
 * @brief storage.type from the configuration chooses the backend at run time.
 */
std::unique_ptr<IArchiveStore> createStore(const StoreConfig& config, std::string& error)
{
    const std::string type = config.type == "postgres" ? std::string("postgresql") : config.type;
    for(std::size_t i = 0; i < sizeof kBackends / sizeof kBackends[0]; ++i)
    {
        if(type != kBackends[i].name)
            continue;
        if(!kBackends[i].built)
        {
            if(type == "mongodb")
                return createMongoStore(config, error);     // its own message about the driver
            error = std::string("this program was built without storage type \"") + type + "\" (needs " +
                    kBackends[i].buildSwitch + "; see make archiver-info)";
            return std::unique_ptr<IArchiveStore>();
        }
        return kBackends[i].create(config, error);
    }
    error = "unknown storage type \"" + config.type + "\" (files, chunks, postgresql, redis, mongodb)";
    return std::unique_ptr<IArchiveStore>();
}

std::vector<std::string> availableBackends()
{
    std::vector<std::string> out;
    for(std::size_t i = 0; i < sizeof kBackends / sizeof kBackends[0]; ++i)
        if(kBackends[i].built)
            out.push_back(kBackends[i].name);
    return out;
}

/**
 * @brief True when the storage type `type` is built in (postgres and postgresql
 *        are the same).
 */
bool backendAvailable(const std::string& type)
{
    const std::string t = type == "postgres" ? std::string("postgresql") : type;
    for(std::size_t i = 0; i < sizeof kBackends / sizeof kBackends[0]; ++i)
        if(t == kBackends[i].name)
            return kBackends[i].built;
    return false;
}

} // namespace db
} // namespace paras
