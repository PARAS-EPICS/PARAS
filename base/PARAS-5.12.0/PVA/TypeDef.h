/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file TypeDef.h
 * @brief Building and walking structure layouts (TypeDef.h): fields are added
 *        as a tree, then offsets are numbered depth-first, which is the
 *        numbering the pvAccess changed-bits use.
 * @date Sep 2, 2026
 * @author radhika
 */

#ifndef TYPEDEF_H_
#define TYPEDEF_H_

#include <stdint.h>
#include <string>
#include <vector>
#include <memory>

/**
 * @brief The pvData field types PARAS handles: structure, structure array,
 *        scalars, scalar arrays, union and variant.
 */
enum  PVATypeCode
{
    Struct,
	StructureArray,
    Bool,
    Int32,
    Int64,
    Float64,
    String,
    StringArray,
	DoubleArray,

    // Added for NTNDArray and other normative types.
    Union,          ///< regular union: children are the members, one selected
    Variant,        ///< "any": holds a value of any type, or nothing
    BoolArray,
    Int8Array,
    UInt8Array,
    Int16Array,
    UInt16Array,
    Int32Array,
    UInt32Array,
    Int64Array,
    UInt64Array,
    Float32Array
};

/**
 * @brief pvData type code of an array type's element (0x22 for Int32Array,
 *        ...); 0xFF if `type` is not one of the typed arrays above.
 */
uint8_t pvDataElementCode(PVATypeCode type);

/** @brief Byte width of a pvData scalar type code (1, 2, 4 or 8). */
unsigned pvDataElementWidth(uint8_t elementCode);

/**
 * @brief The layout of a pvAccess structure: a tree of named, typed fields (the
 *        "introspection" a client receives once per channel).
 *
 * Values live separately in a PVValue. Record types build their TypeDef when a
 * record is created (PVRecordFactory); offsets give each field its bit in the
 * change masks of monitors.
 */
class TypeDef
{
public:

    /**
     * @brief One field of a layout: name, type ID, type code, offset (its bit
     *        in the BitSet), parent and children.
     */
    struct Field
    {
        std::string name;
        std::string id;     // structure type ID
        PVATypeCode type;

        // Index in the flattened field tree.
        uint32_t offset;

        uint32_t parentIndex;



        std::vector<std::unique_ptr<Field>> children;

        Field(const std::string& name_,
              PVATypeCode type_,
              const std::string& id_ = "")
            : name(name_),
              id(id_),
              type(type_),
              offset(0),
              parentIndex(0)
        {}
    };

public:

    TypeDef();

    TypeDef(PVATypeCode type,
            const std::string& id);

    Field* addField(
        Field* parent,
        PVATypeCode type,
        const std::string& name);

    Field* addStruct(
        Field* parent,
        const std::string& name,
        const std::string& id = "");


    Field* addStructArray(
        Field* parent,
        const std::string& name,
        const std::string& elementId = "");

    Field* root();

    const Field* root() const;

    void assignOffsets();

    Field* find(const std::string& path);

    const Field* find(const std::string& path) const;

    uint32_t fieldOffset(const std::string& path) const;

    void dump() const;
    TypeDef buildTestStructureType();
    TypeDef buildNestedStructureType();
   TypeDef buildStructureArrayType();

private:

    std::unique_ptr<Field> _root;

    void assignOffsetsRecursive(
        Field* field,
        Field* parent,
        uint32_t& nextOffset);

    void dumpRecursive(
        const Field* field,
        int level) const;
};

#endif
