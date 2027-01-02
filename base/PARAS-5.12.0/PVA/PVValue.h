/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PVValue.h
 * @brief The value tree (PVValue.h): nodes found or created by dotted path.
 */
#ifndef PVVALUE_H_
#define PVVALUE_H_

#include <map>
#include <string>
#include <vector>
#include <stdint.h>

/**
 * @brief A tree of values addressed by dotted paths, the content of a pvAccess
 * structure:
 *     record.value.setFloat64("value", 3.2);
 *     record.value.setInt32("alarm.severity", 2);
 *     const PVValue::Node* n = record.value.find("display.units");
 *     if(n && n->kind == PVValue::Kind::String) ... n->stringValue ...
 * Each Node holds one kind of value (Kind says which member is used) or,
 * for a structure, its children by name. find() returns null for a path
 * that does not exist; the set*() functions create it.
 */
class PVValue
{
public:

    /** @brief Which member of a Node holds its value. */
    enum class Kind
    {
        None,
        Bool,
        Int32,
        Int64,
        Float64,
        String,
        StringArray,
		DoubleArray,
        Structure,
        StructureArray,
        RawArray,   // typed numeric array: elementCode + little-endian bytes
        Union,      // selected member in children[unionSelector]
        Variant     // value in children[""], or no child for "empty"
    };

    /**
     * @brief One node of the value tree: a scalar, an array, a structure
     *        (children), a union or a variant.
     *
     * `kind` says which member holds the value; the other members are unused.
     * Typed numeric arrays other than double are kept as raw little-endian
     * bytes (`rawBytes`, with `elementCode` the pvData element type).
     */
    struct Node
    {
        Kind kind;

        bool boolValue;
        int32_t int32Value;
        int64_t int64Value;
        double float64Value;

        std::string stringValue;
        std::vector<std::string> stringArrayValue;

        std::vector<double> doubleArrayValue;

        /** @brief Normal structure members. */
        std::map<std::string, Node> children;

        /**
         * @brief Structure-array elements.
         *
         * Example:
         *
         * positions[0]
         * positions[1]
         * positions[2]
         */
        std::vector<Node> structureArrayValue;

        /**
         * @brief RawArray: pvData element type code (0x24 ubyte, 0x25 ushort,
         *        0x42 float, ...) and the elements as little-endian bytes, so
         *        images are stored and sent without per-element conversion.
         */
        uint8_t elementCode;
        std::vector<uint8_t> rawBytes;

        /**
         * @brief Union: name of the selected member; empty = no member
         *        selected.
         */
        std::string unionSelector;

        /** @brief An empty node (Kind::None, no element type). */
        Node()
            : kind(Kind::None),
              boolValue(false),
              int32Value(0),
              int64Value(0),
              float64Value(0.0),
              elementCode(0xFF)
        {
        }
    };

public:

    PVValue();

    Node root;

    /**
     * @brief Merge only fields present in source; used for partial PVA PUTs.
     */
    void mergeFrom(const PVValue& source);

    /**
     * @brief Ensure a path exists (primarily for decoding complete structure
     *        arrays).
     */
    Node* ensureNode(const std::string& path);

    Node* find(
        const std::string& path);

    const Node* find(
        const std::string& path) const;

    bool setBool(
        const std::string& path,
        bool value);

    bool setInt32(
        const std::string& path,
        int32_t value);

    bool setInt64(
        const std::string& path,
        int64_t value);

    bool setFloat64(
        const std::string& path,
        double value);

    bool setString(
        const std::string& path,
        const std::string& value);

    bool setStringArray(
        const std::string& path,
        const std::vector<std::string>& value);

    bool setDoubleArray(
        const std::string& path,
        const std::vector<double>& value);

    /**
     * @brief Typed numeric array: `bytes` holds the elements little-endian.
     */
    bool setRawArray(
        const std::string& path,
        uint8_t elementCode,
        const std::vector<uint8_t>& bytes);
    bool setRawArray(
        const std::string& path,
        uint8_t elementCode,
        const void* bytes,
        std::size_t size);

    /** @brief Union: select `member` and set its value. */
    bool setUnion(
        const std::string& path,
        const std::string& member,
        const Node& memberValue);

    /**
     * @brief Variant: set a value (any node), or clear it with a None node.
     */
    bool setVariant(
        const std::string& path,
        const Node& content);

private:

    Node* findOrCreate(
        const std::string& path);

    static bool parseArrayIndex(
        const std::string& part,
        std::string& name,
        size_t& index);
};

#endif
