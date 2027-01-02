// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ArchiverDB.cpp
 * @brief The archiver's side of the DBLayer: configuration mapping, the
 *        writer's Storage over any DBLayer store, and opening the archive for
 *        reading.
 */
#include "Archiver.h"

namespace paras {
namespace archiver {

namespace {

/**
 * @brief The writer's Storage interface over a DBLayer store: the archive
 *        documents go to writeDocuments() (MongoDB and files store them as they
 *        are; the other backends decode them into their own columns or fields).
 */
class DBStorage : public Storage
{
public:
    /** @brief A Storage on a DBLayer store (takes it over). */
    explicit DBStorage(std::unique_ptr<db::IArchiveStore> store) : store_(std::move(store)) {}
    bool write(const std::vector<std::string>& documents, std::string& error) override
    {
        return store_->writeDocuments(documents, error);
    }
    bool writeSamples(const std::vector<db::Sample>& samples, std::string& error) override
    {
        return store_->write(samples, error);
    }
    std::string describe() const override { return store_->describe(); }

private:
    std::unique_ptr<db::IArchiveStore> store_;
};

} // namespace

bool Storage::writeSamples(const std::vector<db::Sample>& samples, std::string& error)
{
    std::vector<std::string> documents;
    documents.reserve(samples.size());
    for(std::size_t i = 0; i < samples.size(); ++i)
        documents.push_back(db::encodeDocument(samples[i]));
    return write(documents, error);
}

db::StoreConfig storeConfig(const StorageConfig& c, const std::string& type)
{
    db::StoreConfig s;
    s.type = type;
    s.uri = c.uri;
    s.password = c.password;
    s.database = c.database;
    s.collection = c.collection;
    s.prefix = c.prefix;
    s.directory = c.directory;
    s.timeoutSeconds = c.timeoutSeconds;
    s.maxLength = c.maxLength > 0 ? static_cast<uint64_t>(c.maxLength) : 0;
    s.timescale = c.timescale;
    s.stages = c.stages;
    s.catalog = c.catalog;
    s.moveGraceSeconds = c.moveGraceSeconds;
    s.fsync = c.fsync;
    return s;
}

std::unique_ptr<Storage> makeDBStorage(std::unique_ptr<db::IArchiveStore> store)
{
    if(!store)
        return std::unique_ptr<Storage>();
    return std::unique_ptr<Storage>(new DBStorage(std::move(store)));
}

std::unique_ptr<Storage> makeFileStorage(const std::string& directory)
{
    StorageConfig c;
    c.directory = directory;
    std::string error;
    return makeDBStorage(db::createStore(storeConfig(c, "files"), error));
}

/** @brief True when the MongoDB backend is built in. */
bool mongoAvailable()
{
    return db::backendAvailable("mongodb");
}

std::unique_ptr<Storage> makeMongoStorage(const StorageConfig& config, std::string& error)
{
    return makeDBStorage(db::createStore(storeConfig(config, "mongodb"), error));
}

std::unique_ptr<Storage> makeStorage(const StorageConfig& config, std::string& error)
{
    if(config.type == "hybrid")
    {
        std::unique_ptr<Storage> metadata = makeDBStorage(db::createStore(storeConfig(config, config.metadata), error));
        if(!metadata)
            return std::unique_ptr<Storage>();
        return makeHybridStorageWith(config, std::move(metadata), error);
    }
    return makeDBStorage(db::createStore(storeConfig(config, config.type), error));
}

std::unique_ptr<db::IArchiveStore> openArchive(const StorageConfig& config, std::string& error)
{
    if(config.type == "hybrid")
    {
        std::unique_ptr<db::IArchiveStore> metadata = db::createStore(storeConfig(config, config.metadata), error);
        if(!metadata)
            return std::unique_ptr<db::IArchiveStore>();
        return makeHybridReader(config, std::move(metadata), error);
    }
    return db::createStore(storeConfig(config, config.type), error);
}

} // namespace archiver
} // namespace paras
