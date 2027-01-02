// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVAWireMcdcTest.cpp
 * @brief PVAWireMcdcTest: the pvData introspection and value codec
 *        (PVA/PVAWire) on malformed and edge-case input, written to give each
 *        condition of its decisions an independence pair (MC/DC):
 *
 *   - every size field as -1 (0xFF), extended (0xFE + 32-bit), over the
 *     limits, and truncated;
 *   - every type-code branch: structures, unions, variants, bounded strings,
 *     structure/union/variant arrays, fixed/bounded/dynamic scalar arrays,
 *     integers of each width and sign, big-endian messages;
 *   - every write path into a buffer that is too short, at every byte
 *     position (so each "a && b && c" fails at a, at b and at c).
 */
#include "PVA/PVAWire.h"
#include "PVA/TypeDef.h"

#include <cstdio>
#include <cstring>
#include <vector>

using namespace pvawire;

static int g_checks = 0, g_failures = 0;
#define CHECK(cond) do { ++g_checks; if(!(cond)) { ++g_failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

typedef std::vector<uint8_t> Bytes;

/** @brief Decode a field description from `b` with `cache`. */
static bool desc(const Bytes& b, std::shared_ptr<WireField>& f, IntrospectionCache& cache)
{
    BufferReader in(b.data(), b.size());
    return readFieldDesc(in, cache, f);
}

/** @brief True when `b` decodes as a field description. */
static bool desc(const Bytes& b)
{
    IntrospectionCache cache;
    std::shared_ptr<WireField> f;
    return desc(b, f, cache);
}

/** @brief FieldDesc followed by its value. */
static bool typed(const Bytes& b, PVValue& v, bool bigEndian = false)
{
    IntrospectionCache cache;
    BufferReader in(b.data(), b.size());
    if(bigEndian)
        in.setByteOrder(Endian::Big);
    return readFieldWithType(in, cache, v);
}

/** @brief True when `b` decodes as a typed value. */
static bool typed(const Bytes& b)
{
    PVValue v;
    return typed(b, v);
}

/**
 * @brief Every prefix of a valid encoding must be refused (truncation at each
 *        byte).
 */
static bool everyPrefixFails(const Bytes& b)
{
    for(std::size_t n = 0; n < b.size(); ++n)
        if(typed(Bytes(b.begin(), b.begin() + n)))
            return false;
    return typed(b);
}

/** @brief Checks: introspection decoding. */
static void introspection()
{
    /* Structure: id, member count, members. */
    CHECK(desc({ 0x80, 0x00, 0x00 }));                                  // empty structure
    CHECK(!desc({ 0x80 }));                                             // id missing
    CHECK(!desc({ 0x80, 0x00 }));                                       // count missing
    CHECK(!desc({ 0x80, 0x00, 0xFF }));                                 // count -1
    CHECK(!desc({ 0x80, 0x00, 0xFE, 0x89, 0x13, 0x00, 0x00 }));         // count 5001 > 4096
    CHECK(desc({ 0x80, 0x00, 0xFE, 0x00, 0x00, 0x00, 0x00 }));          // count 0, extended form
    CHECK(!desc({ 0x80, 0x00, 0x01 }));                                 // member name missing
    CHECK(!desc({ 0x80, 0x00, 0x01, 0x01, 'a' }));                      // member type missing
    CHECK(!desc({ 0x80, 0x00, 0x01, 0x01, 'a', 0xFF }));                // member type null
    CHECK(desc({ 0x81, 0x00, 0x01, 0x01, 'a', 0x22 }));                 // union of one int
    CHECK(desc({ 0x82 }) && desc({ 0x8A }));                            // variant, variant array

    /* Cache: FULL_WITH_ID stores, ONLY_ID refers; unknown key; short key. */
    IntrospectionCache cache;
    std::shared_ptr<WireField> f;
    CHECK(desc({ 0xFD, 0x07, 0x00, 0x22 }, f, cache) && cache.count(7) == 1);
    CHECK(desc({ 0xFE, 0x07, 0x00 }, f, cache) && f && f->code == 0x22);
    CHECK(!desc({ 0xFE, 0x08, 0x00 }, f, cache));
    CHECK(!desc({ 0xFE, 0x07 }, f, cache));
    CHECK(!desc({ 0xFD, 0x09, 0x00 }, f, cache));                       // FULL_WITH_ID, type missing
    CHECK(!desc(Bytes()));

    /* Bounded string; structure / union arrays (element required). */
    CHECK(desc({ 0x83, 0x10 }) && !desc({ 0x83, 0xFF }) && !desc({ 0x83 }));
    CHECK(desc({ 0x88, 0x80, 0x00, 0x00 }));
    CHECK(!desc({ 0x88, 0xFF }));                                       // element null
    CHECK(!desc({ 0x89 }));                                             // element missing

    /* Scalar kinds: bool 0x00, int 0x20, float 0x40, string 0x60; 0xA0 invalid. */
    CHECK(desc({ 0x00 }) && desc({ 0x20 }) && desc({ 0x43 }) && desc({ 0x60 }));
    CHECK(!desc({ 0xA0 }) && !desc({ 0xC3 }));
    /* Arrays: dynamic 0x08, bounded 0x10 and fixed 0x18 carry a size. */
    CHECK(desc({ 0x2A }) && desc({ 0x32, 0x04 }) && desc({ 0x3A, 0x04 }));
    CHECK(!desc({ 0x32, 0xFF }) && !desc({ 0x3A }));

    /* Depth limit: structures nested deeper than the decoder allows. */
    Bytes deep;
    for(int i = 0; i < 100; ++i)
    {
        deep.push_back(0x80); deep.push_back(0x00); deep.push_back(0x01); deep.push_back(0x01); deep.push_back('x');
    }
    deep.push_back(0x22);
    CHECK(!desc(deep));
}

/** @brief Checks: value decoding. */
static void values()
{
    PVValue v;
    /* Integers of each width and sign (little- and big-endian). */
    CHECK(typed({ 0x20, 0xFF }, v) && v.root.kind == PVValue::Kind::Int32 && v.root.int32Value == -1);           // int8
    CHECK(typed({ 0x24, 0xFF }, v) && v.root.int32Value == 255);                                                // uint8
    CHECK(typed({ 0x21, 0x00, 0x80 }, v) && v.root.int32Value == -32768);                                       // int16
    CHECK(typed({ 0x21, 0x80, 0x00 }, v, true) && v.root.int32Value == -32768);                                 // big-endian
    CHECK(typed({ 0x22, 0xFF, 0xFF, 0xFF, 0xFF }, v) && v.root.kind == PVValue::Kind::Int32 && v.root.int32Value == -1);
    CHECK(typed({ 0x26, 0xFF, 0xFF, 0xFF, 0xFF }, v) && v.root.kind == PVValue::Kind::Int64 && v.root.int64Value == 4294967295LL);
    CHECK(typed({ 0x23, 1, 0, 0, 0, 0, 0, 0, 0 }, v) && v.root.kind == PVValue::Kind::Int64 && v.root.int64Value == 1);
    CHECK(typed({ 0x27, 2, 0, 0, 0, 0, 0, 0, 0 }, v) && v.root.int64Value == 2);
    CHECK(!typed({ 0x22, 1, 2 }));
    /* Floats, bools, strings. */
    float f = 1.5f; uint32_t fr; std::memcpy(&fr, &f, 4);
    CHECK(typed({ 0x42, uint8_t(fr), uint8_t(fr >> 8), uint8_t(fr >> 16), uint8_t(fr >> 24) }, v) && v.root.float64Value == 1.5);
    CHECK(!typed({ 0x42, 0, 0 }) && !typed({ 0x43, 0, 0, 0 }));
    CHECK(typed({ 0x00, 0x01 }, v) && v.root.boolValue && !typed({ 0x00 }));
    CHECK(typed({ 0x60, 0x02, 'h', 'i' }, v) && v.root.stringValue == "hi");
    CHECK(!typed({ 0x60, 0x05, 'h' }));                                  // string longer than the buffer
    CHECK(typed({ 0x60, 0xFF }, v) && v.root.stringValue.empty());        // null string
    CHECK(typed({ 0x83, 0x08, 0x01, 'z' }, v) && v.root.stringValue == "z");

    /* Union: selector -1 (none), in range, out of range, missing. */
    CHECK(typed({ 0x81, 0x00, 0x01, 0x01, 'a', 0x22, 0xFF }, v) && v.root.unionSelector.empty());
    CHECK(typed({ 0x81, 0x00, 0x01, 0x01, 'a', 0x22, 0x00, 5, 0, 0, 0 }, v) && v.root.unionSelector == "a");
    CHECK(!typed({ 0x81, 0x00, 0x01, 0x01, 'a', 0x22, 0x03 }));
    CHECK(!typed({ 0x81, 0x00, 0x01, 0x01, 'a', 0x22 }));
    /* Variant: null content, content, bad content type. */
    CHECK(typed({ 0x82, 0xFF }, v) && v.root.kind == PVValue::Kind::Variant);
    CHECK(typed({ 0x82, 0x22, 9, 0, 0, 0 }, v) && v.root.children[""].int32Value == 9);
    CHECK(!typed({ 0x82, 0xA0 }) && !typed({ 0x82, 0x22, 9 }));

    /* Structure array: count -1, too many, element absent/present, element short. */
    const Bytes sa = { 0x88, 0x80, 0x00, 0x01, 0x01, 'v', 0x22 };
    Bytes b = sa; b.push_back(0x02); b.push_back(0x00); b.push_back(0x01); for(int i = 0; i < 4; ++i) b.push_back(7);
    CHECK(typed(b, v) && v.root.structureArrayValue.size() == 2);
    b = sa; b.push_back(0xFF);
    CHECK(!typed(b));
    b = sa; b.push_back(0xFE); b.push_back(0x41); b.push_back(0x42); b.push_back(0x0F); b.push_back(0x00);   // 1000001
    CHECK(!typed(b));
    b = sa; b.push_back(0x01);
    CHECK(!typed(b));                                                     // presence byte missing
    b = sa; b.push_back(0x01); b.push_back(0x01); b.push_back(7);
    CHECK(!typed(b));                                                     // element truncated
    /* Variant array: count bad, null element, element, bad element type, short element. */
    CHECK(typed({ 0x8A, 0x02, 0xFF, 0x22, 3, 0, 0, 0 }, v) && v.root.structureArrayValue.size() == 2);
    CHECK(!typed({ 0x8A, 0xFF }) && !typed({ 0x8A, 0x01, 0xA0 }) && !typed({ 0x8A, 0x01, 0x22, 3 }));
    CHECK(!typed({ 0x8A, 0xFE, 0x41, 0x42, 0x0F, 0x00 }));

    /* Scalar arrays: strings, doubles, raw numbers; fixed size; big-endian. */
    CHECK(typed({ 0x68, 0x02, 0x01, 'a', 0x00 }, v) && v.root.stringArrayValue.size() == 2);
    CHECK(!typed({ 0x68, 0x02, 0x01, 'a' }));
    CHECK(typed({ 0x4B, 0x01, 0, 0, 0, 0, 0, 0, 0xF0, 0x3F }, v) && v.root.doubleArrayValue[0] == 1.0);
    CHECK(!typed({ 0x4B, 0x01, 0, 0 }) && !typed({ 0x4B, 0xFF }) && !typed({ 0x4B }));
    CHECK(typed({ 0x29, 0x02, 0x01, 0x02, 0x03, 0x04 }, v) && v.root.kind == PVValue::Kind::RawArray &&
          v.root.rawBytes[0] == 0x01);                                    // int16[2], little-endian kept
    CHECK(typed({ 0x29, 0x02, 0x01, 0x02, 0x03, 0x04 }, v, true) && v.root.rawBytes[0] == 0x02);   // big-endian swapped
    CHECK(typed({ 0x2C, 0x02, 0x07, 0x08 }, v, true) && v.root.rawBytes[0] == 0x07);              // uint8: no swap
    CHECK(typed({ 0x29, 0x00 }, v) && v.root.rawBytes.empty());
    CHECK(!typed({ 0x29, 0x03, 0x01, 0x02 }));                            // more elements than bytes
    CHECK(typed({ 0x3C, 0x02, 0x05, 0x06 }, v) && v.root.rawBytes.size() == 2);   // fixed uint8[2]: no count on the wire
    CHECK(!typed({ 0x29, 0xFE, 0x81, 0x96, 0x98, 0x00 }));                // 10000001 elements
    CHECK(typed({ 0xFF }, v));                                            // null type: empty value
    CHECK(everyPrefixFails({ 0x80, 0x01, 'S', 0x02, 0x01, 'a', 0x22, 0x01, 'b', 0x60, 1, 0, 0, 0, 0x01, 'x' }));
}

/* ---- Writes into short buffers ------------------------------------------------ */

/**
 * @brief Run `f` on every prefix of the encoding: each must fail cleanly
 *        (truncated input).
 */
template <typename F>
static bool failsAtEveryShortLength(std::size_t full, F write)
{
    std::vector<uint8_t> buf(full + 16);
    BufferWriter ok(buf.data(), buf.size());
    if(!write(ok))
        return false;
    for(std::size_t n = 0; n < full; ++n)
    {
        BufferWriter w(buf.data(), n);
        if(write(w))
            return false;
    }
    return true;
}

/** @brief Checks: the writers. */
static void writes()
{
    CHECK(failsAtEveryShortLength(2, [](BufferWriter& w) { return writeLE16(w, 0x1234); }));
    CHECK(failsAtEveryShortLength(5, [](BufferWriter& w) { return writeSize(w, 300); }));
    CHECK(failsAtEveryShortLength(4, [](BufferWriter& w) { return writeString(w, "abc"); }));
    CHECK(failsAtEveryShortLength(1, [](BufferWriter& w) { return writeString(w, std::string()); }));
    CHECK(failsAtEveryShortLength(1, [](BufferWriter& w) { return writeStatus(w, STATUS_OK); }));
    CHECK(failsAtEveryShortLength(5, [](BufferWriter& w) { return writeStatus(w, STATUS_OK, "ok!"); }));
    CHECK(failsAtEveryShortLength(6, [](BufferWriter& w) { return writeStatus(w, STATUS_ERROR, "bad"); }));

    /* A structure with every kind writeValue handles. */
    TypeDef t(PVATypeCode::Struct, "test:t");
    TypeDef::Field* root = t.root();
    t.addField(root, PVATypeCode::Bool, "b");
    t.addField(root, PVATypeCode::Int32, "i");
    t.addField(root, PVATypeCode::Int64, "l");
    t.addField(root, PVATypeCode::Float64, "d");
    t.addField(root, PVATypeCode::String, "s");
    t.addField(root, PVATypeCode::StringArray, "sa");
    t.addField(root, PVATypeCode::DoubleArray, "da");
    t.addField(root, PVATypeCode::UInt16Array, "ua");
    TypeDef::Field* u = t.addField(root, PVATypeCode::Union, "u");
    t.addField(u, PVATypeCode::Int32, "one");
    t.addField(u, PVATypeCode::String, "two");
    t.addField(root, PVATypeCode::Variant, "var");
    TypeDef::Field* arr = t.addStructArray(root, "arr", "elem_t");
    t.addField(arr, PVATypeCode::Int32, "x");
    t.assignOffsets();

    PVValue v;
    PVValue::Node& r = v.root;
    r.kind = PVValue::Kind::Structure;
    r.children["b"].kind = PVValue::Kind::Bool; r.children["b"].boolValue = true;
    r.children["i"].kind = PVValue::Kind::Int32; r.children["i"].int32Value = -7;
    r.children["s"].kind = PVValue::Kind::String; r.children["s"].stringValue = "str";
    r.children["sa"].kind = PVValue::Kind::StringArray; r.children["sa"].stringArrayValue = { "a", "bc" };
    r.children["da"].kind = PVValue::Kind::DoubleArray; r.children["da"].doubleArrayValue = { 1.0, 2.0 };
    r.children["ua"].kind = PVValue::Kind::RawArray; r.children["ua"].elementCode = 0x25;
    r.children["ua"].rawBytes = { 1, 0, 2, 0 };
    r.children["u"].kind = PVValue::Kind::Union; r.children["u"].unionSelector = "two";
    r.children["u"].children["two"].kind = PVValue::Kind::String; r.children["u"].children["two"].stringValue = "q";
    r.children["var"].kind = PVValue::Kind::Variant;
    r.children["var"].children[""].kind = PVValue::Kind::Int32; r.children["var"].children[""].int32Value = 4;
    r.children["arr"].kind = PVValue::Kind::StructureArray;
    PVValue::Node e; e.kind = PVValue::Kind::Structure; e.children["x"].kind = PVValue::Kind::Int32; e.children["x"].int32Value = 3;
    r.children["arr"].structureArrayValue = { e, e };

    std::vector<uint8_t> buf(4096);
    BufferWriter w(buf.data(), buf.size());
    CHECK(writeFieldWithType(w, t, v));
    const std::size_t full = w.position();
    /* Round trip, and every shorter buffer fails. */
    PVValue back;
    CHECK(typed(Bytes(buf.begin(), buf.begin() + full), back) && back.root.children["u"].unionSelector == "two" &&
          back.root.children["arr"].structureArrayValue.size() == 2 && back.root.children["ua"].rawBytes.size() == 4 &&
          back.root.children["var"].children[""].int32Value == 4 && back.root.children["b"].boolValue);
    CHECK(failsAtEveryShortLength(full, [&](BufferWriter& x) { return writeFieldWithType(x, t, v); }));

    /* Same type, the value's optional parts absent: empty union, empty
     * variant, no arrays, false bool (all written from defaults). */
    PVValue empty;
    std::vector<uint8_t> b2(4096);
    BufferWriter w2(b2.data(), b2.size());
    CHECK(writeFieldWithType(w2, t, empty));
    CHECK(failsAtEveryShortLength(w2.position(), [&](BufferWriter& x) { return writeFieldWithType(x, t, empty); }));
    /* Union selector that is not a member; raw array of the wrong element type. */
    PVValue bad = v;
    bad.root.children["u"].unionSelector = "three";
    BufferWriter w3(b2.data(), b2.size());
    CHECK(!writeFieldWithType(w3, t, bad));
    bad = v;
    bad.root.children["ua"].elementCode = 0x22;
    BufferWriter w4(b2.data(), b2.size());
    CHECK(!writeFieldWithType(w4, t, bad));
    bad = v;
    bad.root.children["ua"].kind = PVValue::Kind::Int32;                 // not a raw array: written empty
    BufferWriter w5(b2.data(), b2.size());
    CHECK(writeFieldWithType(w5, t, bad));
    /* Double array held as raw float64 bytes. */
    bad = v;
    bad.root.children["da"].kind = PVValue::Kind::RawArray; bad.root.children["da"].elementCode = 0x43;
    bad.root.children["da"].rawBytes.assign(8, 0);
    BufferWriter w6(b2.data(), b2.size());
    CHECK(writeFieldWithType(w6, t, bad));
    bad.root.children["da"].elementCode = 0x42;                          // raw, not float64: written from the (empty) doubles
    BufferWriter w7(b2.data(), b2.size());
    CHECK(writeFieldWithType(w7, t, bad));
    /* Variant contents of every kind writeNodeDesc knows. */
    const PVValue::Kind kinds[] = { PVValue::Kind::Bool, PVValue::Kind::Int64, PVValue::Kind::Float64, PVValue::Kind::String,
                                    PVValue::Kind::StringArray, PVValue::Kind::DoubleArray, PVValue::Kind::RawArray,
                                    PVValue::Kind::Structure };
    for(PVValue::Kind k : kinds)
    {
        PVValue x = v;
        PVValue::Node& c = x.root.children["var"].children[""];
        c = PVValue::Node();
        c.kind = k;
        if(k == PVValue::Kind::RawArray) { c.elementCode = 0x25; c.rawBytes = { 1, 0 }; }
        BufferWriter wx(b2.data(), b2.size());
        CHECK(writeFieldWithType(wx, t, x));
    }
    /* No type at all: null FieldDesc. */
    TypeDef none;
    BufferWriter w8(b2.data(), b2.size());
    CHECK(writeFieldWithType(w8, none, v) && b2[0] == 0xFF);
    BufferWriter w9(b2.data(), 0);
    CHECK(!writeFieldWithType(w9, none, v));

    /* nodeText of each scalar kind. */
    PVValue::Node n;
    n.kind = PVValue::Kind::Bool; n.boolValue = false;
    CHECK(nodeText(n) == "false");
    n.kind = PVValue::Kind::Int64; n.int64Value = -5;
    CHECK(nodeText(n) == "-5");
    n.kind = PVValue::Kind::Float64; n.float64Value = 0.25;
    CHECK(nodeText(n) == "0.25");
    n.kind = PVValue::Kind::StringArray;
    CHECK(nodeText(n).empty());
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    introspection();
    values();
    writes();
    if(g_failures)
    {
        std::printf("PVAWireMcdcTest: FAIL (%d of %d checks)\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PVAWireMcdcTest: PASS (%d checks: malformed and truncated introspection and values, every type branch, "
                "big-endian, writes failing at every byte)\n", g_checks);
    return 0;
}
