// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVAWire.cpp
 * @brief Low-level pvAccess encoding: the message header, sizes (1 byte for <
 *        254, else 0xFE plus 4 bytes, 0xFF for null), strings (size then
 *        UTF-8), and the byte order the connection agreed on.
 */
#include "PVAWire.h"

#include <algorithm>
#include <cstring>
#include <sstream>

namespace pvawire {

bool writeNodeValue(BufferWriter& out, const PVValue::Node& node);

namespace {

const uint8_t NULL_TYPE = 0xFF;
const uint8_t ONLY_ID = 0xFE;
const uint8_t FULL_WITH_ID = 0xFD;
const int MAX_DEPTH = 32;   ///< nesting guard against hostile input

/**
 * @brief One byte.
 *
 * @return false when the data ended
 */
bool readByte(BufferReader& in, uint8_t& b) { return in.readU8(b); }

bool readFieldDescDepth(BufferReader& in, IntrospectionCache& cache,
                        std::shared_ptr<WireField>& field, int depth);
bool readValueDepth(BufferReader& in, const WireField& field, IntrospectionCache& cache,
                    PVValue::Node& node, int depth);

/** @brief Structure / union member list: id, count, (name, FieldDesc)*. */
bool readMembers(BufferReader& in, IntrospectionCache& cache, WireField& f, int depth)
{
    if(!readString(in, f.id))
        return false;
    int64_t count = 0;
    if(!readSize(in, count) || count < 0 || count > 4096)
        return false;
    for(int64_t i = 0; i < count; ++i)
    {
        std::string name;
        std::shared_ptr<WireField> child;
        if(!readString(in, name) || !readFieldDescDepth(in, cache, child, depth + 1) || !child)
            return false;
        f.fields.push_back(std::make_pair(name, child));
    }
    return true;
}

/**
 * @brief Read a type description. 0xFD "full with id" stores it in the
 *        connection's introspection cache under an id, 0xFE "only id" refers to
 *        one stored before.
 *
 * Nesting is limited to 32 levels, so a hostile peer cannot recurse without
 * end.
 */
bool readFieldDescDepth(BufferReader& in, IntrospectionCache& cache,
                        std::shared_ptr<WireField>& field, int depth)
{
    if(depth > MAX_DEPTH)
        return false;
    uint8_t code = 0;
    if(!readByte(in, code))
        return false;

    if(code == NULL_TYPE)
    {
        field.reset();
        return true;
    }
    if(code == ONLY_ID || code == FULL_WITH_ID)
    {
        uint16_t key = 0;
        if(!readLE16(in, key))
            return false;
        if(code == ONLY_ID)
        {
            IntrospectionCache::const_iterator it = cache.find(key);
            if(it == cache.end())
                return false;
            field = it->second;
            return true;
        }
        if(!readFieldDescDepth(in, cache, field, depth + 1))
            return false;
        cache[key] = field;
        return true;
    }

    field = std::make_shared<WireField>();
    field->code = code;

    switch(code)
    {
    case 0x80:  // structure
    case 0x81:  // union
        return readMembers(in, cache, *field, depth);
    case 0x82:  // variant
        return true;
    case 0x83:  // bounded string
    {
        int64_t size = 0;
        if(!readSize(in, size) || size < 0)
            return false;
        field->boundedSize = static_cast<uint32_t>(size);
        return true;
    }
    case 0x88:  // structure array
    case 0x89:  // union array
        return readFieldDescDepth(in, cache, field->element, depth + 1) && field->element;
    case 0x8A:  // variant array
        return true;
    default:
        break;
    }

    // Scalars and scalar arrays.
    const uint8_t kind = code & 0xE0;
    if(kind != 0x00 && kind != 0x20 && kind != 0x40 && kind != 0x60)
        return false;
    const uint8_t array = code & 0x18;
    if(array == 0x10 || array == 0x18)
    {
        int64_t size = 0;
        if(!readSize(in, size) || size < 0)
            return false;
        field->boundedSize = static_cast<uint32_t>(size);
    }
    return true;
}

/** @brief One scalar of the given type code into a value node. */
bool readScalar(BufferReader& in, uint8_t code, PVValue::Node& node, double* asDouble, std::string* asString)
{
    const uint8_t kind = code & 0xE0;
    if(kind == 0x00)
    {
        uint8_t b = 0;
        if(!readByte(in, b)) return false;
        node.kind = PVValue::Kind::Bool;
        node.boolValue = b != 0;
        if(asDouble) *asDouble = b ? 1.0 : 0.0;
        return true;
    }
    if(kind == 0x20)
    {
        const bool isUnsigned = (code & 0x04) != 0;
        const unsigned width = 1u << (code & 0x03);
        uint64_t raw = 0;
        for(unsigned i = 0; i < width; ++i)
        {
            uint8_t b = 0;
            if(!readByte(in, b)) return false;
            const unsigned shift = in.byteOrder() == Endian::Big ? 8 * (width - 1 - i) : 8 * i;
            raw |= static_cast<uint64_t>(b) << shift;
        }
        int64_t v;
        if(isUnsigned || width == 8)
            v = static_cast<int64_t>(raw);
        else
        {
            const uint64_t sign = 1ull << (8 * width - 1);
            v = (raw & sign) ? static_cast<int64_t>(raw | ~((sign << 1) - 1)) : static_cast<int64_t>(raw);
        }
        if(width < 4 || (width == 4 && !isUnsigned))
        {
            node.kind = PVValue::Kind::Int32;
            node.int32Value = static_cast<int32_t>(v);
        }
        else
        {
            node.kind = PVValue::Kind::Int64;
            node.int64Value = v;
        }
        if(asDouble) *asDouble = static_cast<double>(v);
        return true;
    }
    if(kind == 0x40)
    {
        double d = 0.0;
        if((code & 0x03) == 2)
        {
            uint32_t raw = 0; float f = 0.0f;
            if(!readLE32(in, raw)) return false;
            std::memcpy(&f, &raw, 4);
            d = f;
        }
        else
        {
            uint64_t raw = 0;
            if(!readLE64(in, raw)) return false;
            std::memcpy(&d, &raw, 8);
        }
        node.kind = PVValue::Kind::Float64;
        node.float64Value = d;
        if(asDouble) *asDouble = d;
        return true;
    }
    // string
    std::string s;
    if(!readString(in, s)) return false;
    node.kind = PVValue::Kind::String;
    node.stringValue = s;
    if(asString) *asString = s;
    return true;
}

/**
 * @brief A value of the given type, recursively (structures, unions, variants
 *        with their own type description, arrays), with the same depth limit.
 */
bool readValueDepth(BufferReader& in, const WireField& field, IntrospectionCache& cache,
                    PVValue::Node& node, int depth)
{
    if(depth > MAX_DEPTH)
        return false;
    node = PVValue::Node();

    switch(field.code)
    {
    case 0x80:
        node.kind = PVValue::Kind::Structure;
        for(std::size_t i = 0; i < field.fields.size(); ++i)
            if(!readValueDepth(in, *field.fields[i].second, cache, node.children[field.fields[i].first], depth + 1))
                return false;
        return true;
    case 0x81:
    {
        int64_t selector = 0;
        if(!readSize(in, selector))
            return false;
        node.kind = PVValue::Kind::Union;
        if(selector < 0)
            return true;
        if(selector >= static_cast<int64_t>(field.fields.size()))
            return false;
        const std::pair<std::string, std::shared_ptr<WireField> >& member = field.fields[selector];
        node.unionSelector = member.first;
        return readValueDepth(in, *member.second, cache, node.children[member.first], depth + 1);
    }
    case 0x82:
    {
        std::shared_ptr<WireField> inner;
        if(!readFieldDescDepth(in, cache, inner, depth + 1))
            return false;
        node.kind = PVValue::Kind::Variant;
        return !inner || readValueDepth(in, *inner, cache, node.children[std::string()], depth + 1);
    }
    case 0x83:
        return readScalar(in, 0x60, node, 0, 0);
    case 0x88:
    case 0x89:
    {
        int64_t count = 0;
        if(!readSize(in, count) || count < 0 || count > 1000000)
            return false;
        node.kind = PVValue::Kind::StructureArray;
        for(int64_t i = 0; i < count; ++i)
        {
            uint8_t present = 0;
            if(!readByte(in, present))
                return false;
            PVValue::Node element;
            if(present && !readValueDepth(in, *field.element, cache, element, depth + 1))
                return false;
            node.structureArrayValue.push_back(element);
        }
        return true;
    }
    case 0x8A:
    {
        int64_t count = 0;
        if(!readSize(in, count) || count < 0 || count > 1000000)
            return false;
        node.kind = PVValue::Kind::StructureArray;
        for(int64_t i = 0; i < count; ++i)
        {
            std::shared_ptr<WireField> inner;
            if(!readFieldDescDepth(in, cache, inner, depth + 1))
                return false;
            PVValue::Node element;
            if(inner && !readValueDepth(in, *inner, cache, element, depth + 1))
                return false;
            node.structureArrayValue.push_back(element);
        }
        return true;
    }
    default:
        break;
    }

    const uint8_t array = field.code & 0x18;
    const uint8_t scalarCode = field.code & ~0x18;
    if(array == 0)
        return readScalar(in, scalarCode, node, 0, 0);

    int64_t count = field.boundedSize;
    if(array != 0x18 && (!readSize(in, count) || count < 0))
        return false;
    if(count > 10000000)
        return false;
    if((scalarCode & 0xE0) == 0x60)
    {
        node.kind = PVValue::Kind::StringArray;
        for(int64_t i = 0; i < count; ++i)
        {
            std::string s;
            if(!readString(in, s)) return false;
            node.stringArrayValue.push_back(s);
        }
        return true;
    }
    if(scalarCode == 0x43)
    {
        node.kind = PVValue::Kind::DoubleArray;
        for(int64_t i = 0; i < count; ++i)
        {
            PVValue::Node element;
            double d = 0.0;
            if(!readScalar(in, scalarCode, element, &d, 0)) return false;
            node.doubleArrayValue.push_back(d);
        }
        return true;
    }

    /* Other numeric arrays (images): keep the elements as little-endian
     * bytes; a big-endian message is converted element by element. */
    const unsigned width = pvDataElementWidth(scalarCode);
    if(static_cast<uint64_t>(count) * width > in.remaining())
        return false;
    node.kind = PVValue::Kind::RawArray;
    node.elementCode = scalarCode;
    node.rawBytes.resize(static_cast<std::size_t>(count) * width);
    if(count > 0 && !in.readBytes(&node.rawBytes[0], node.rawBytes.size()))
        return false;
    if(in.byteOrder() == Endian::Big && width > 1)
        for(std::size_t e = 0; e < node.rawBytes.size(); e += width)
            std::reverse(node.rawBytes.begin() + e, node.rawBytes.begin() + e + width);
    return true;
}

/** @brief The wire type code of a PARAS type (Int32 -> 0x22 ...). */
uint8_t typeCode(PVATypeCode type)
{
    switch(type)
    {
    case PVATypeCode::Bool: return 0x00;
    case PVATypeCode::Int32: return 0x22;
    case PVATypeCode::Int64: return 0x23;
    case PVATypeCode::Float64: return 0x43;
    case PVATypeCode::String: return 0x60;
    case PVATypeCode::StringArray: return 0x68;
    case PVATypeCode::DoubleArray: return 0x4B;
    case PVATypeCode::StructureArray: return 0x88;
    case PVATypeCode::Union: return 0x81;
    case PVATypeCode::Variant: return 0x82;
    case PVATypeCode::Struct: return 0x80;
    default:
    {
        const uint8_t element = pvDataElementCode(type);
        return element == 0xFF ? 0x80 : static_cast<uint8_t>(element | 0x08);
    }
    }
}

/** @brief FieldDesc of a value node, used for the content of a variant. */
bool writeNodeDesc(BufferWriter& out, const PVValue::Node& node)
{
    switch(node.kind)
    {
    case PVValue::Kind::Bool: return out.writeU8(0x00);
    case PVValue::Kind::Int32: return out.writeU8(0x22);
    case PVValue::Kind::Int64: return out.writeU8(0x23);
    case PVValue::Kind::Float64: return out.writeU8(0x43);
    case PVValue::Kind::String: return out.writeU8(0x60);
    case PVValue::Kind::StringArray: return out.writeU8(0x68);
    case PVValue::Kind::DoubleArray: return out.writeU8(0x4B);
    case PVValue::Kind::RawArray: return out.writeU8(static_cast<uint8_t>(node.elementCode | 0x08));
    default: return out.writeU8(0xFF);   // structures and empty: sent as null
    }
}

/**
 * @brief A raw (already encoded) array: the element count, then the bytes as
 *        stored.
 */
bool writeRaw(BufferWriter& out, const PVValue::Node& node)
{
    const unsigned width = pvDataElementWidth(node.elementCode);
    if(!writeSize(out, static_cast<uint32_t>(node.rawBytes.size() / width)))
        return false;
    return node.rawBytes.empty() || out.writeBytes(&node.rawBytes[0], node.rawBytes.size());
}

/**
 * @brief A structure's or union's member list: type ID, count, then each
 *        member's name and field description.
 */
bool writeMembers(BufferWriter& out, const TypeDef::Field& field, const std::string& id)
{
    if(!writeString(out, id) || !writeSize(out, static_cast<uint32_t>(field.children.size())))
        return false;
    for(std::size_t i = 0; i < field.children.size(); ++i)
        if(!writeString(out, field.children[i]->name) || !writeFieldDesc(out, *field.children[i]))
            return false;
    return true;
}

/**
 * @brief The child `name` of `node`, or null when the node is null or has no
 *        such child.
 */
const PVValue::Node* child(const PVValue::Node* node, const std::string& name)
{
    if(node == 0)
        return 0;
    std::map<std::string, PVValue::Node>::const_iterator it = node->children.find(name);
    return it == node->children.end() ? 0 : &it->second;
}

/** @brief A double as 8 bytes of IEEE 754, little-endian. */
bool writeDouble(BufferWriter& out, double d)
{
    uint64_t raw = 0;
    std::memcpy(&raw, &d, 8);
    return writeLE64(out, raw);
}

} // namespace

// ---- Primitives ---------------------------------------------------------------
/**
 * @brief A 16-bit value, little-endian.
 *
 * @return false when it did not fit
 */
bool writeLE16(BufferWriter& out, uint16_t v)
{
    return out.writeU8(static_cast<uint8_t>(v)) && out.writeU8(static_cast<uint8_t>(v >> 8));
}
/**
 * @brief A 32-bit value, little-endian.
 *
 * @return false when it did not fit
 */
bool writeLE32(BufferWriter& out, uint32_t v)
{
    for(int i = 0; i < 4; ++i)
        if(!out.writeU8(static_cast<uint8_t>(v >> (8 * i)))) return false;
    return true;
}
/**
 * @brief A 64-bit value, little-endian.
 *
 * @return false when it did not fit
 */
bool writeLE64(BufferWriter& out, uint64_t v)
{
    for(int i = 0; i < 8; ++i)
        if(!out.writeU8(static_cast<uint8_t>(v >> (8 * i)))) return false;
    return true;
}
/**
 * @brief A pvData size: one byte for 0 to 253, else 0xFE and 4 bytes
 *        little-endian.
 */
bool writeSize(BufferWriter& out, uint32_t size)
{
    if(size < 254)
        return out.writeU8(static_cast<uint8_t>(size));
    return out.writeU8(0xFE) && writeLE32(out, size);
}
/**
 * @brief A pvData string: its size, then the UTF-8 bytes (no terminating NUL).
 */
bool writeString(BufferWriter& out, const std::string& text)
{
    return writeSize(out, static_cast<uint32_t>(text.size())) &&
           (text.empty() || out.writeBytes(text.data(), text.size()));
}

/**
 * @brief The "LE" readers decode in the reader's byte order (little-endian
 *        unless the handler marked the reader big-endian from the message
 *        header).
 */
bool readLE16(BufferReader& in, uint16_t& v)
{
    uint8_t a = 0, b = 0;
    if(!in.readU8(a) || !in.readU8(b)) return false;
    v = in.byteOrder() == Endian::Big ? static_cast<uint16_t>((a << 8) | b)
                                      : static_cast<uint16_t>(a | (b << 8));
    return true;
}
/**
 * @brief A 32-bit value in the message's byte order (BufferReader::byteOrder();
 *        little-endian unless the peer said big).
 *
 * @return false when the data ended
 */
bool readLE32(BufferReader& in, uint32_t& v)
{
    v = 0;
    for(int i = 0; i < 4; ++i)
    {
        uint8_t b = 0;
        if(!in.readU8(b)) return false;
        v |= static_cast<uint32_t>(b) << (in.byteOrder() == Endian::Big ? 8 * (3 - i) : 8 * i);
    }
    return true;
}
/**
 * @brief A 64-bit value in the message's byte order.
 *
 * @return false when the data ended
 */
bool readLE64(BufferReader& in, uint64_t& v)
{
    v = 0;
    for(int i = 0; i < 8; ++i)
    {
        uint8_t b = 0;
        if(!in.readU8(b)) return false;
        v |= static_cast<uint64_t>(b) << (in.byteOrder() == Endian::Big ? 8 * (7 - i) : 8 * i);
    }
    return true;
}
/** @brief A size: 1 byte below 254, 0xFE then 4 bytes, 0xFF for null (-1). */
bool readSize(BufferReader& in, int64_t& size)
{
    uint8_t b = 0;
    if(!in.readU8(b)) return false;
    if(b == 0xFF) { size = -1; return true; }
    if(b == 0xFE)
    {
        uint32_t v = 0;
        if(!readLE32(in, v)) return false;
        size = static_cast<int32_t>(v);
        return true;
    }
    size = b;
    return true;
}
/**
 * @brief A pvData string: size then bytes.
 *
 * A size of -1 (null string) or 0 gives "".
 *
 * @return false when the data ended or the size is larger than what is left
 */
bool readString(BufferReader& in, std::string& text)
{
    int64_t size = 0;
    if(!readSize(in, size)) return false;
    if(size <= 0) { text.clear(); return true; }
    if(static_cast<uint64_t>(size) > in.remaining()) return false;
    text.resize(static_cast<std::size_t>(size));
    return in.readBytes(&text[0], text.size());
}

bool writeStatus(BufferWriter& out, StatusType type, const std::string& message)
{
    if(type == STATUS_OK && message.empty())
        return out.writeU8(0xFF);
    return out.writeU8(static_cast<uint8_t>(type)) && writeString(out, message) && writeString(out, std::string());
}

// ---- Introspection and values ------------------------------------------------------
bool readFieldDesc(BufferReader& in, IntrospectionCache& cache, std::shared_ptr<WireField>& field)
{
    return readFieldDescDepth(in, cache, field, 0);
}

bool readValue(BufferReader& in, const WireField& field, IntrospectionCache& cache, PVValue::Node& node)
{
    return readValueDepth(in, field, cache, node, 0);
}

bool readFieldWithType(BufferReader& in, IntrospectionCache& cache, PVValue& value)
{
    value = PVValue();
    std::shared_ptr<WireField> field;
    if(!readFieldDesc(in, cache, field))
        return false;
    return !field || readValue(in, *field, cache, value.root);
}

bool writeFieldDesc(BufferWriter& out, const TypeDef::Field& field)
{
    const uint8_t code = typeCode(field.type);
    if(!out.writeU8(code))
        return false;
    if(field.type == PVATypeCode::Struct)
        return writeMembers(out, field, field.id);
    if(field.type == PVATypeCode::StructureArray)
        return out.writeU8(0x80) && writeMembers(out, field, field.id);
    if(field.type == PVATypeCode::Union)
        return writeMembers(out, field, field.id);
    return true;
}

/**
 * @brief Write a value in its field's type (a missing node as the default).
 */
bool writeValue(BufferWriter& out, const TypeDef::Field& field, const PVValue::Node* node)
{
    switch(field.type)
    {
    case PVATypeCode::Struct:
        for(std::size_t i = 0; i < field.children.size(); ++i)
            if(!writeValue(out, *field.children[i], child(node, field.children[i]->name)))
                return false;
        return true;
    case PVATypeCode::StructureArray:
    {
        const std::size_t n = node ? node->structureArrayValue.size() : 0;
        if(!writeSize(out, static_cast<uint32_t>(n)))
            return false;
        for(std::size_t e = 0; e < n; ++e)
        {
            if(!out.writeU8(1))
                return false;
            for(std::size_t i = 0; i < field.children.size(); ++i)
                if(!writeValue(out, *field.children[i], child(&node->structureArrayValue[e], field.children[i]->name)))
                    return false;
        }
        return true;
    }
    case PVATypeCode::Bool:
        return out.writeU8(node && node->boolValue ? 1 : 0);
    case PVATypeCode::Int32:
        return writeLE32(out, static_cast<uint32_t>(node ? node->int32Value : 0));
    case PVATypeCode::Int64:
        return writeLE64(out, static_cast<uint64_t>(node ? node->int64Value : 0));
    case PVATypeCode::Float64:
        return writeDouble(out, node ? node->float64Value : 0.0);
    case PVATypeCode::String:
        return writeString(out, node ? node->stringValue : std::string());
    case PVATypeCode::StringArray:
    {
        const std::size_t n = node ? node->stringArrayValue.size() : 0;
        if(!writeSize(out, static_cast<uint32_t>(n)))
            return false;
        for(std::size_t i = 0; i < n; ++i)
            if(!writeString(out, node->stringArrayValue[i]))
                return false;
        return true;
    }
    case PVATypeCode::Union:
    {
        if(node == 0 || node->unionSelector.empty())
            return out.writeU8(0xFF);                     // no member selected
        for(std::size_t i = 0; i < field.children.size(); ++i)
        {
            if(field.children[i]->name != node->unionSelector)
                continue;
            return writeSize(out, static_cast<uint32_t>(i)) &&
                   writeValue(out, *field.children[i], child(node, node->unionSelector));
        }
        return false;                                     // selector not a member
    }
    case PVATypeCode::Variant:
    {
        const PVValue::Node* content = child(node, std::string());
        if(content == 0)
            return out.writeU8(0xFF);
        return writeNodeDesc(out, *content) && writeNodeValue(out, *content);
    }
    case PVATypeCode::BoolArray: case PVATypeCode::Int8Array: case PVATypeCode::UInt8Array:
    case PVATypeCode::Int16Array: case PVATypeCode::UInt16Array: case PVATypeCode::Int32Array:
    case PVATypeCode::UInt32Array: case PVATypeCode::Int64Array: case PVATypeCode::UInt64Array:
    case PVATypeCode::Float32Array:
    {
        if(node == 0 || node->kind != PVValue::Kind::RawArray)
            return writeSize(out, 0);
        if(node->elementCode != pvDataElementCode(field.type))
            return false;
        return writeRaw(out, *node);
    }
    case PVATypeCode::DoubleArray:
    {
        if(node != 0 && node->kind == PVValue::Kind::RawArray && node->elementCode == 0x43)
            return writeRaw(out, *node);
        const std::size_t n = node ? node->doubleArrayValue.size() : 0;
        if(!writeSize(out, static_cast<uint32_t>(n)))
            return false;
        for(std::size_t i = 0; i < n; ++i)
            if(!writeDouble(out, node->doubleArrayValue[i]))
                return false;
        return true;
    }
    }
    return false;
}

bool writeFieldWithType(BufferWriter& out, const TypeDef& type, const PVValue& value)
{
    const TypeDef::Field* root = type.root();
    if(root == 0)
        return out.writeU8(NULL_TYPE);
    return writeFieldDesc(out, *root) && writeValue(out, *root, &value.root);
}

std::string nodeText(const PVValue::Node& node)
{
    std::ostringstream s;
    switch(node.kind)
    {
    case PVValue::Kind::String: return node.stringValue;
    case PVValue::Kind::Bool: return node.boolValue ? "true" : "false";
    case PVValue::Kind::Int32: s << node.int32Value; break;
    case PVValue::Kind::Int64: s << node.int64Value; break;
    case PVValue::Kind::Float64: s.precision(17); s << node.float64Value; break;
    default: return std::string();
    }
    return s.str();
}

} // namespace pvawire

namespace pvawire {

/** @brief Data of a variant's content, matching writeNodeDesc(). */
bool writeNodeValue(BufferWriter& out, const PVValue::Node& node)
{
    switch(node.kind)
    {
    case PVValue::Kind::Bool: return out.writeU8(node.boolValue ? 1 : 0);
    case PVValue::Kind::Int32: return writeLE32(out, static_cast<uint32_t>(node.int32Value));
    case PVValue::Kind::Int64: return writeLE64(out, static_cast<uint64_t>(node.int64Value));
    case PVValue::Kind::Float64: { uint64_t r; std::memcpy(&r, &node.float64Value, 8); return writeLE64(out, r); }
    case PVValue::Kind::String: return writeString(out, node.stringValue);
    case PVValue::Kind::StringArray:
        if(!writeSize(out, static_cast<uint32_t>(node.stringArrayValue.size()))) return false;
        for(std::size_t i = 0; i < node.stringArrayValue.size(); ++i)
            if(!writeString(out, node.stringArrayValue[i])) return false;
        return true;
    case PVValue::Kind::DoubleArray:
        if(!writeSize(out, static_cast<uint32_t>(node.doubleArrayValue.size()))) return false;
        for(std::size_t i = 0; i < node.doubleArrayValue.size(); ++i)
        { uint64_t r; std::memcpy(&r, &node.doubleArrayValue[i], 8); if(!writeLE64(out, r)) return false; }
        return true;
    case PVValue::Kind::RawArray: return writeRaw(out, node);
    default: return true;   // null content: no data
    }
}

/** @brief A server type as the client-side type description. */
std::shared_ptr<WireField> toWireField(const TypeDef::Field& field)
{
    std::shared_ptr<WireField> w = std::make_shared<WireField>();
    w->code = typeCode(field.type);
    w->id = field.id;
    if(field.type == PVATypeCode::StructureArray)
    {
        w->element = std::make_shared<WireField>();
        w->element->code = 0x80;
        w->element->id = field.id;
        for(std::size_t i = 0; i < field.children.size(); ++i)
            w->element->fields.push_back(std::make_pair(field.children[i]->name, toWireField(*field.children[i])));
        return w;
    }
    for(std::size_t i = 0; i < field.children.size(); ++i)
        w->fields.push_back(std::make_pair(field.children[i]->name, toWireField(*field.children[i])));
    return w;
}

bool readTypedValue(BufferReader& in, const TypeDef::Field& field, PVValue::Node& node)
{
    IntrospectionCache cache;   // variants in a PUT carry their own type
    return readValue(in, *toWireField(field), cache, node);
}

} // namespace pvawire
