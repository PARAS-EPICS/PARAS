// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file client.hpp
 * @brief Test stub of mongocxx/client.hpp (client, database, collection,
 *        cursor, results) so the archiver tests build without the MongoDB C++
 *        driver.
 */
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include <bsoncxx/document.hpp>
#include <mongocxx/options/find.hpp>
#include <mongocxx/options/insert.hpp>
#include <mongocxx/uri.hpp>
namespace mongocxx {
namespace result {
/** @brief MongoDB driver stub: insert_many. */
class insert_many { public: std::int32_t inserted_count() const; };
/** @brief MongoDB driver stub: insert_one. */
class insert_one {};
}
/** @brief MongoDB driver stub: cursor. */
class cursor
{
public:
    /** @brief MongoDB driver stub: iterator. */
    class iterator
    {
    public:
        bsoncxx::document::view operator*() const;
        iterator& operator++();
        bool operator!=(const iterator&) const;
    };
    iterator begin();
    iterator end();
};
/** @brief MongoDB driver stub: collection. */
class collection
{
public:
    template<typename Container>
    std::optional<result::insert_many> insert_many(const Container& documents, const options::insert& options);
    std::int64_t count_documents(bsoncxx::document::view_or_value filter);
    cursor find(bsoncxx::document::view_or_value filter);
    cursor find(bsoncxx::document::view_or_value filter, const options::find& options);
    std::optional<result::insert_one> insert_one(bsoncxx::document::view_or_value document);
    void drop();
};
/** @brief MongoDB driver stub: database. */
class database
{
public:
    bool has_collection(const std::string& name) const;
    bsoncxx::document::value run_command(bsoncxx::document::view_or_value command);
    collection operator[](const std::string& name) const;
    void drop();
};
/** @brief MongoDB driver stub: client. */
class client
{
public:
    explicit client(const uri& u);
    database operator[](const std::string& name) const;
};
}
