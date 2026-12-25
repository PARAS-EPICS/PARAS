/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PVVALUE_H_
#define PVVALUE_H_

#include <map>
#include <string>
#include <vector>
#include <stdint.h>

class PVValue
{
public:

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

        /*
         * Normal structure members.
         */
        std::map<std::string, Node> children;

        /*
         * Structure-array elements.
         *
         * Example:
         *
         * positions[0]
         * positions[1]
         * positions[2]
         */
        std::vector<Node> structureArrayValue;

        /*
         * RawArray: pvData element type code (0x24 ubyte, 0x25 ushort,
         * 0x42 float, ...) and the elements as little-endian bytes, so
         * images are stored and sent without per-element conversion.
         */
        uint8_t elementCode;
        std::vector<uint8_t> rawBytes;

        /* Union: name of the selected member; empty = no member selected. */
        std::string unionSelector;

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

    /* Merge only fields present in source; used for partial PVA PUTs. */
    void mergeFrom(const PVValue& source);

    /* Ensure a path exists (primarily for decoding complete structure arrays). */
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

    /* Typed numeric array: `bytes` holds the elements little-endian. */
    bool setRawArray(
        const std::string& path,
        uint8_t elementCode,
        const std::vector<uint8_t>& bytes);
    bool setRawArray(
        const std::string& path,
        uint8_t elementCode,
        const void* bytes,
        std::size_t size);

    /* Union: select `member` and set its value. */
    bool setUnion(
        const std::string& path,
        const std::string& member,
        const Node& memberValue);

    /* Variant: set a value (any node), or clear it with a None node. */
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
