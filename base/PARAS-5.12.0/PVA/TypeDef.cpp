// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file TypeDef.cpp
 * @brief Building and walking structure layouts (TypeDef.h): fields are added
 *        as a tree, then offsets are numbered depth-first, which is the
 *        numbering the pvAccess changed-bits use.
 */
#include "TypeDef.h"
#include "PVALog.h"

#include <stdio.h>
#include <stdexcept>
#include <sstream>
#include <stdexcept>

/** @brief An empty layout (no root); used before a record's type is built. */
TypeDef::TypeDef()
{
}

/**
 * @brief A layout whose root is a field of type `type` with the type ID `id`
 *        ("epics:nt/NTScalar:1.0").
 */
TypeDef::TypeDef(
    PVATypeCode type,
    const std::string& id)
{
    _root.reset(
        new Field(id, type, id));
}

/**
 * @brief The root field (the whole structure), or null for an empty layout.
 */
TypeDef::Field* TypeDef::root()
{
    return _root.get();
}

/** @brief The root field, read-only. */
const TypeDef::Field* TypeDef::root() const
{
    return _root.get();
}

/**
 * @brief Add a member of the given type to a structure (parent) and return it.
 *
 * Offsets are numbered later, by assignOffsets().
 */
TypeDef::Field* TypeDef::addField(
    Field* parent,
    PVATypeCode type,
    const std::string& name)
{
    if(!parent)
        throw std::runtime_error(
            "addField(): null parent");

    if(parent->type != PVATypeCode::Struct &&
       parent->type != PVATypeCode::StructureArray &&
       parent->type != PVATypeCode::Union)
    {
        throw std::runtime_error(
            "addField(): parent is not a structure or union");
    }

    parent->children.emplace_back(
        new Field(name, type));

    return parent->children.back().get();
}

/**
 * @brief Add a sub-structure `name` with type ID `id` under `parent`.
 *
 * @return the new field, or null when parent is null
 */
TypeDef::Field* TypeDef::addStruct(
    Field* parent,
    const std::string& name,
    const std::string& id)
{
    if(!parent)
        return nullptr;

    parent->children.emplace_back(
        new Field(name, PVATypeCode::Struct, id));

    return parent->children.back().get();
}


/**
 * @brief Add a structure-array member whose elements have the type id
 *        elementId; the element's members are then added to the returned field.
 */
TypeDef::Field* TypeDef::addStructArray(
    Field* parent,
    const std::string& name,
    const std::string& elementId)
{
    if(!parent)
        throw std::runtime_error(
            "addStructArray(): null parent");

    if(parent->type != PVATypeCode::Struct)
        throw std::runtime_error(
            "addStructArray(): parent is not a structure");

    parent->children.emplace_back(
        new Field(
            name,
            PVATypeCode::StructureArray,
            elementId));

    return parent->children.back().get();
}
/**
 * @brief Number the fields depth-first: a structure gets its offset, then its
 *        members in order.
 *
 * This is the numbering of the pvAccess changed-bits.
 */
void TypeDef::assignOffsetsRecursive(
	    Field* field,
	    Field* parent,
	    uint32_t& nextOffset)
	{
	    field->offset = nextOffset++;

	    if(parent)
	        field->parentIndex =
	            field->offset - parent->offset;
	    else
	        field->parentIndex = 0;

	    /* pvData numbers only the fields of structures. A structure array,
	     * a union or a variant is one field of the change set: its contents
	     * are always sent whole, and its members get no bit of their own.
	     * (Numbering structure-array members shifted the bit of every later
	     * field away from the client's numbering.) */
	    if(field->type != Struct)
	    {
	        for(auto& child : field->children)
	        {
	            child->offset = field->offset;
	            child->parentIndex = 0;
	        }
	        return;
	    }

	    for(auto& child : field->children)
	    {
	        assignOffsetsRecursive(
	            child.get(),
	            field,
	            nextOffset);
	    }
	}

/**
 * @brief Number every field depth-first from the root (offset 0), the numbering
 *        the pvAccess BitSet uses.
 *
 * Call it once the layout is complete.
 */
void TypeDef::assignOffsets()
{
    if(!_root)
        return;

    uint32_t nextOffset = 0;

    assignOffsetsRecursive(
        _root.get(),
        nullptr,
        nextOffset);
}
/**
 * @brief The field at a dotted path ("alarm.severity"), or null (see the const
 *        find()).
 */
TypeDef::Field* TypeDef::find(
    const std::string& path)
{
    return const_cast<Field*>(
        static_cast<const TypeDef*>(this)->find(path));
}

/** @brief The field at a dotted path, or null. */
const TypeDef::Field* TypeDef::find(
    const std::string& path) const
{
    if(!_root)
        return nullptr;

    if(path.empty())
        return _root.get();

    const Field* current = _root.get();

    size_t start = 0;

    while(start < path.size())
    {
        size_t end = path.find('.', start);

        if(end == std::string::npos)
            end = path.size();

        std::string name =
            path.substr(start, end - start);

        const Field* next = nullptr;

        for(const auto& child : current->children)
        {
            if(child->name == name)
            {
                next = child.get();
                break;
            }
        }

        if(!next)
            return nullptr;

        current = next;

        start = end + 1;
    }

    return current;
}

/** @brief The pvData name of a type code, for dump(). */
static const char* typeName(PVATypeCode type)
{
    switch(type)
    {
    case PVATypeCode::Struct:      return "structure";
    case PVATypeCode::StructureArray:
        return "structure[]";
    case PVATypeCode::Bool:        return "boolean";
    case PVATypeCode::Int32:       return "int";
    case PVATypeCode::Int64:       return "long";
    case PVATypeCode::Float64:     return "double";
    case PVATypeCode::String:      return "string";
    case PVATypeCode::StringArray: return "string[]";
    }

    return "?";
}

/** @brief Print the type as a tree, with offsets (debugging). */
void TypeDef::dumpRecursive(
    const Field* field,
    int level) const
{
    if(!field)
        return;

    std::string indent(level * 2, ' ');

    if(field->type == PVATypeCode::Struct ||
    		   field->type == PVATypeCode::StructureArray)
    {
        PVA_LOG(LogLevel::DEBUG,
            "%s%u  %-20s %-10s id=%s parent=%u",
            indent.c_str(),
            field->offset,
            field->name.c_str(),
            typeName(field->type),
            field->id.c_str(),
            field->parentIndex);
    }
    else
    {
        PVA_LOG(LogLevel::DEBUG,
            "%s%u  %-20s %-10s parent=%u",
            indent.c_str(),
            field->offset,
            field->name.c_str(),
            typeName(field->type),
            field->parentIndex);
    }

    for(const auto& child : field->children)
    {
        dumpRecursive(child.get(), level + 1);
    }
}

/** @brief Print the layout as an indented tree (DEBUG log). */
void TypeDef::dump() const
{
    if(!_root)
        return;

    dumpRecursive(_root.get(), 0);
}

/** @brief Example types used by the tests and the demo records below. */
TypeDef TypeDef::buildTestStructureType()
{
    TypeDef type(
        PVATypeCode::Struct,
        "testStructure");

    TypeDef::Field* root = type.root();

    type.addField(
        root,
        PVATypeCode::Float64,
        "temperature");

    type.addField(
        root,
        PVATypeCode::Float64,
        "pressure");

    type.addField(
        root,
        PVATypeCode::Int32,
        "status");

    type.addField(
        root,
        PVATypeCode::String,
        "message");

    type.assignOffsets();

    return type;
}

/**
 * @brief An example layout (position.x/y/z and status); nothing calls it.
 */
TypeDef TypeDef::buildNestedStructureType()
{
    TypeDef type(
        PVATypeCode::Struct,
        "nestedStructure");

    TypeDef::Field* root = type.root();

    TypeDef::Field* position =
        type.addStruct(
            root,
            "position",
            "position");

    type.addField(
        position,
        PVATypeCode::Float64,
        "x");

    type.addField(
        position,
        PVATypeCode::Float64,
        "y");

    type.addField(
        position,
        PVATypeCode::Float64,
        "z");

    type.addField(
        root,
        PVATypeCode::Int32,
        "status");

    type.assignOffsets();

    return type;
}

/**
 * @brief An example layout with an array of structures; nothing calls it.
 */
TypeDef TypeDef::buildStructureArrayType()
{
    TypeDef type(
        PVATypeCode::Struct,
        "structureArray");

    TypeDef::Field* root =
        type.root();

    /*
     * positions[]
     *
     * Element structure:
     *
     *     x   double
     *     y   double
     *     z   double
     */
    TypeDef::Field* positions =
        type.addStructArray(
            root,
            "positions",
            "position_t");

    type.addField(
        positions,
        PVATypeCode::Float64,
        "x");

    type.addField(
        positions,
        PVATypeCode::Float64,
        "y");

    type.addField(
        positions,
        PVATypeCode::Float64,
        "z");

    /*
     * status
     */
    type.addField(
        root,
        PVATypeCode::Int32,
        "status");

    /*
     * Assign flattened field offsets.
     */
    type.assignOffsets();

    return type;
}

/** @brief The type code of an array's element (Int32Array -> Int32 ...). */
uint8_t pvDataElementCode(PVATypeCode type)
{
    switch(type)
    {
    case BoolArray:    return 0x00;
    case Int8Array:    return 0x20;
    case Int16Array:   return 0x21;
    case Int32Array:   return 0x22;
    case Int64Array:   return 0x23;
    case UInt8Array:   return 0x24;
    case UInt16Array:  return 0x25;
    case UInt32Array:  return 0x26;
    case UInt64Array:  return 0x27;
    case Float32Array: return 0x42;
    case DoubleArray:  return 0x43;
    default:           return 0xFF;
    }
}

unsigned pvDataElementWidth(uint8_t elementCode)
{
    if((elementCode & 0xE0) == 0x00)
        return 1;                               // boolean
    if((elementCode & 0xE0) == 0x20)
        return 1u << (elementCode & 0x03);      // integers
    return (elementCode & 0x03) == 2 ? 4 : 8;   // float, double
}
