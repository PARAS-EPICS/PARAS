// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file NTNDArray.cpp
 * @brief EPICS normative type NTNDArray (epics:nt/NTNDArray:1.0): N-dimensional
 *        detector data such as camera images, as served by areaDetector and
 *        shown by image viewers.
 *
 * Implements NTNDArray.h.
 */
#include "NTNDArray.h"

#include <cstring>

namespace ntndarray {

namespace {

/**
 * @brief One member of the NTNDArray value union: its name, the PARAS field
 *        type and the pvData element code.
 */
struct Member { const char* name; PVATypeCode type; uint8_t code; };

/** @brief Union members in the order of the NTNDArray standard. */
const Member MEMBERS[] = {
    { "booleanValue", BoolArray,    0x00 },
    { "byteValue",    Int8Array,    0x20 },
    { "shortValue",   Int16Array,   0x21 },
    { "intValue",     Int32Array,   0x22 },
    { "longValue",    Int64Array,   0x23 },
    { "ubyteValue",   UInt8Array,   0x24 },
    { "ushortValue",  UInt16Array,  0x25 },
    { "uintValue",    UInt32Array,  0x26 },
    { "ulongValue",   UInt64Array,  0x27 },
    { "floatValue",   Float32Array, 0x42 },
    { "doubleValue",  DoubleArray,  0x43 },
};

/**
 * @brief Add a time_t sub-structure `name` (secondsPastEpoch, nanoseconds,
 *        userTag) under `parent`.
 */
void addTime(TypeDef& t, TypeDef::Field* parent, const char* name)
{
    TypeDef::Field* f = t.addStruct(parent, name, "time_t");
    t.addField(f, Int64, "secondsPastEpoch");
    t.addField(f, Int32, "nanoseconds");
    t.addField(f, Int32, "userTag");
}

} // namespace

/**
 * @brief The NTNDArray type (epics:nt/NTNDArray:1.0): value (a union of typed
 *        arrays), codec, sizes, dimension[], uniqueId, timestamps, attribute[],
 *        alarm.
 */
void buildType(TypeDef& t)
{
    t = TypeDef(Struct, "epics:nt/NTNDArray:1.0");
    TypeDef::Field* root = t.root();

    TypeDef::Field* value = t.addField(root, Union, "value");
    for(std::size_t i = 0; i < sizeof(MEMBERS) / sizeof(MEMBERS[0]); ++i)
        t.addField(value, MEMBERS[i].type, MEMBERS[i].name);

    TypeDef::Field* codec = t.addStruct(root, "codec", "codec_t");
    t.addField(codec, String, "name");
    t.addField(codec, Variant, "parameters");

    t.addField(root, Int64, "compressedSize");
    t.addField(root, Int64, "uncompressedSize");

    TypeDef::Field* dimension = t.addStructArray(root, "dimension", "dimension_t");
    t.addField(dimension, Int32, "size");
    t.addField(dimension, Int32, "offset");
    t.addField(dimension, Int32, "fullSize");
    t.addField(dimension, Int32, "binning");
    t.addField(dimension, Bool, "reverse");

    t.addField(root, Int32, "uniqueId");
    addTime(t, root, "dataTimeStamp");

    TypeDef::Field* attribute = t.addStructArray(root, "attribute", "epics:nt/NTAttribute:1.0");
    t.addField(attribute, String, "name");
    t.addField(attribute, Variant, "value");
    t.addField(attribute, String, "descriptor");
    t.addField(attribute, Int32, "sourceType");
    t.addField(attribute, String, "source");

    t.addField(root, String, "descriptor");

    TypeDef::Field* alarm = t.addStruct(root, "alarm", "alarm_t");
    t.addField(alarm, Int32, "severity");
    t.addField(alarm, Int32, "status");
    t.addField(alarm, String, "message");

    addTime(t, root, "timeStamp");

    TypeDef::Field* display = t.addStruct(root, "display", "display_t");
    t.addField(display, Float64, "limitLow");
    t.addField(display, Float64, "limitHigh");
    t.addField(display, String, "description");
    t.addField(display, String, "format");
    t.addField(display, String, "units");

    t.assignOffsets();
}

namespace {
/** @brief An empty value for a field of that type, recursively. */
void initNode(const TypeDef::Field& field, PVValue::Node& node)
{
    node = PVValue::Node();
    switch(field.type)
    {
    case Struct:
        node.kind = PVValue::Kind::Structure;
        for(std::size_t i = 0; i < field.children.size(); ++i)
            initNode(*field.children[i], node.children[field.children[i]->name]);
        return;
    case StructureArray: node.kind = PVValue::Kind::StructureArray; return;
    case Union: node.kind = PVValue::Kind::Union; return;
    case Variant: node.kind = PVValue::Kind::Variant; return;
    case Bool: node.kind = PVValue::Kind::Bool; return;
    case Int32: node.kind = PVValue::Kind::Int32; return;
    case Int64: node.kind = PVValue::Kind::Int64; return;
    case Float64: node.kind = PVValue::Kind::Float64; return;
    case String: node.kind = PVValue::Kind::String; return;
    case StringArray: node.kind = PVValue::Kind::StringArray; return;
    case DoubleArray: node.kind = PVValue::Kind::DoubleArray; return;
    default:
        node.kind = PVValue::Kind::RawArray;
        node.elementCode = pvDataElementCode(field.type);
        return;
    }
}
}

void initValue(const TypeDef& type, PVValue& value)
{
    if(type.root() != 0)
        initNode(*type.root(), value.root);
}

bool elementFromFtvl(const std::string& ftvl, uint8_t& code)
{
    static const struct { const char* ftvl; uint8_t code; } TABLE[] = {
        { "CHAR", 0x20 }, { "UCHAR", 0x24 }, { "SHORT", 0x21 }, { "USHORT", 0x25 },
        { "LONG", 0x22 }, { "ULONG", 0x26 }, { "INT64", 0x23 }, { "UINT64", 0x27 },
        { "FLOAT", 0x42 }, { "DOUBLE", 0x43 },
    };
    for(std::size_t i = 0; i < sizeof(TABLE) / sizeof(TABLE[0]); ++i)
        if(ftvl == TABLE[i].ftvl) { code = TABLE[i].code; return true; }
    return false;
}

const char* unionMember(uint8_t code)
{
    for(std::size_t i = 0; i < sizeof(MEMBERS) / sizeof(MEMBERS[0]); ++i)
        if(MEMBERS[i].code == code)
            return MEMBERS[i].name;
    return nullptr;
}

std::size_t elementCount(const PVValue& value)
{
    const PVValue::Node* u = value.find("value");
    if(u == nullptr || u->unionSelector.empty())
        return 0;
    std::map<std::string, PVValue::Node>::const_iterator m = u->children.find(u->unionSelector);
    if(m == u->children.end())
        return 0;
    if(m->second.kind == PVValue::Kind::DoubleArray)
        return m->second.doubleArrayValue.size();
    if(m->second.kind != PVValue::Kind::RawArray)
        return 0;
    return m->second.rawBytes.size() / pvDataElementWidth(m->second.elementCode);
}

std::size_t dimensionProduct(const PVValue& value)
{
    const PVValue::Node* d = value.find("dimension");
    if(d == nullptr || d->structureArrayValue.empty())
        return 0;
    std::size_t product = 1;
    for(std::size_t i = 0; i < d->structureArrayValue.size(); ++i)
    {
        std::map<std::string, PVValue::Node>::const_iterator s = d->structureArrayValue[i].children.find("size");
        product *= (s == d->structureArrayValue[i].children.end() || s->second.int32Value < 0)
                   ? 0 : static_cast<std::size_t>(s->second.int32Value);
    }
    return product;
}

/**
 * @brief Fill an NTNDArray value from one frame: data, codec, sizes and
 *        dimensions.
 */
bool setFrame(PVValue& v, const Frame& f)
{
    const char* member = unionMember(f.elementCode);
    if(member == nullptr)
        return false;
    const unsigned width = pvDataElementWidth(f.elementCode);
    if(f.bytes % width != 0)
        return false;
    std::size_t product = f.dims.empty() ? 0 : 1;
    for(std::size_t i = 0; i < f.dims.size(); ++i)
        product *= f.dims[i] < 0 ? 0 : static_cast<std::size_t>(f.dims[i]);
    if(f.codec.empty() && product != f.bytes / width)
        return false;

    PVValue::Node array;
    array.kind = PVValue::Kind::RawArray;
    array.elementCode = f.elementCode;
    const uint8_t* bytes = static_cast<const uint8_t*>(f.data);
    array.rawBytes.assign(bytes, bytes + f.bytes);
    if(!v.setUnion("value", member, array))
        return false;

    v.setString("codec.name", f.codec);
    v.setVariant("codec.parameters", PVValue::Node());
    const int64_t uncompressed = static_cast<int64_t>(product * width);
    v.setInt64("compressedSize", f.codec.empty() ? uncompressed : static_cast<int64_t>(f.bytes));
    v.setInt64("uncompressedSize", uncompressed);

    PVValue::Node* dimension = v.ensureNode("dimension");
    dimension->kind = PVValue::Kind::StructureArray;
    dimension->structureArrayValue.clear();
    for(std::size_t i = 0; i < f.dims.size(); ++i)
    {
        PVValue::Node d;
        d.kind = PVValue::Kind::Structure;
        PVValue::Node n; n.kind = PVValue::Kind::Int32;
        n.int32Value = f.dims[i]; d.children["size"] = n; d.children["fullSize"] = n;
        n.int32Value = 0; d.children["offset"] = n;
        n.int32Value = 1; d.children["binning"] = n;
        PVValue::Node r; r.kind = PVValue::Kind::Bool; r.boolValue = false; d.children["reverse"] = r;
        dimension->structureArrayValue.push_back(d);
    }

    v.setInt32("uniqueId", f.uniqueId);
    v.setInt64("dataTimeStamp.secondsPastEpoch", f.secondsPastEpoch);
    v.setInt32("dataTimeStamp.nanoseconds", f.nanoseconds);
    v.setInt32("dataTimeStamp.userTag", 0);
    v.setInt64("timeStamp.secondsPastEpoch", f.secondsPastEpoch);
    v.setInt32("timeStamp.nanoseconds", f.nanoseconds);
    v.setInt32("timeStamp.userTag", 0);

    PVValue::Node* attribute = v.ensureNode("attribute");
    attribute->kind = PVValue::Kind::StructureArray;
    attribute->structureArrayValue.clear();
    for(std::size_t i = 0; i < f.attributes.size(); ++i)
    {
        const Attribute& a = f.attributes[i];
        PVValue::Node e; e.kind = PVValue::Kind::Structure;
        PVValue::Node s; s.kind = PVValue::Kind::String;
        s.stringValue = a.name; e.children["name"] = s;
        s.stringValue = a.descriptor; e.children["descriptor"] = s;
        s.stringValue = a.source; e.children["source"] = s;
        PVValue::Node t; t.kind = PVValue::Kind::Int32; t.int32Value = a.sourceType; e.children["sourceType"] = t;
        PVValue::Node any; any.kind = PVValue::Kind::Variant;
        if(a.value.kind != PVValue::Kind::None)
            any.children[std::string()] = a.value;
        e.children["value"] = any;
        attribute->structureArrayValue.push_back(e);
    }
    return true;
}

} // namespace ntndarray
