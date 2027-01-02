/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_JSON_H
#define PARAS_JSON_H

/**
 * @file Json.h
 * @brief A small JSON reader for database info() values (Q:group), relaxed as
 *        EPICS 7 accepts it: keys and string values may be unquoted words
 *        (letters, digits and _ + - . : *), as well as "quoted".
 *
 * Objects keep their key order.
 */

#include <string>
#include <utility>
#include <vector>

namespace paras {

/**
 * @brief One node of a parsed JSON document.
 *
 * `type` says which of the members holds its content; objects and arrays hold
 * further JsonValues, so a document is a tree. get("key") finds a member of an
 * object (null if absent).
 */
struct JsonValue
{
    /** @brief The JSON value types. */
    enum Type { NUL, BOOL, NUMBER, STRING, OBJECT, ARRAY };
    Type type;
    bool boolean;
    double number;
    std::string text;                                       ///< STRING (and the word read)
    std::vector<std::pair<std::string, JsonValue> > members; ///< OBJECT, in order
    std::vector<JsonValue> items;                            ///< ARRAY

    /** @brief null. */
    JsonValue() : type(NUL), boolean(false), number(0.0), text(), members(), items() {}

    /** @brief The member `key` of an object, or null. */
    const JsonValue* get(const std::string& key) const
    {
        for(std::size_t i = 0; i < members.size(); ++i)
            if(members[i].first == key)
                return &members[i].second;
        return 0;
    }
};

/**
 * @brief Parse `text`; false with `error` (position and reason) if it is not
 *        valid.
 */
bool parseJson(const std::string& text, JsonValue& out, std::string& error);

} // namespace paras

#endif
