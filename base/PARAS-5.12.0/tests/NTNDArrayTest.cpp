// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file NTNDArrayTest.cpp
 * @brief NTNDArray (epics:nt/NTNDArray:1.0).
 *
 *  1. Type: FieldDesc matches the standard (union value with 11 typed arrays,
 *     variant codec.parameters, dimension_t[], NTAttribute[] with variant).
 *  2. Change-set numbering matches pvData: unions, variants and structure
 *     arrays are one field each.
 *  3. ndarray record from a .db definition (FTVL, DIMS, NELM).
 *  4. GET of a 1024x1024 ushort frame (2 MB) round-trips through the
 *     serializer; the reply buffer grows to fit.
 *  5. Client PUT through the IOC: a valid frame is accepted, a frame whose
 *     dimensions do not match its data is rejected, NELM is enforced.
 *  6. Simulation device: new frame per processing, uniqueId, attribute.
 *  7. Simulation pattern: every element type and shape (rows wider than the
 *     256-level period, 1-D, 3-D) matches the reference per-element encoding
 *     over several frames.
 */
#include "PVA/PVAConnection.h"
#include "PVA/PVAWire.h"
#include "PVA/NTNDArray.h"
#include "PARASIOC.h"
#include "PARASRegisterRecordDeviceDriver.h"
#include "DeviceSupportDBD.h"
#include "paras_config.h"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

/** @brief An ITcpSocket that keeps what the connection sends. */
class CaptureSocket : public pva::osal::ITcpSocket
{
public:
    bool listen(uint16_t, int) override { return true; }
    pva::osal::ITcpSocket* accept() override { return nullptr; }
    int send(const uint8_t* d, std::size_t n) override { std::lock_guard<std::mutex> l(m_); b_.insert(b_.end(), d, d + n); return static_cast<int>(n); }
    int receive(uint8_t*, std::size_t) override { return -1; }
    void setReceiveTimeoutSeconds(int) override {}
    void setSendTimeoutMilliseconds(int) override {}
    void shutdown() override {}
    void close() override {}
    std::vector<uint8_t> takeLast(uint8_t command)
    {
        std::lock_guard<std::mutex> l(m_);
        std::vector<uint8_t> found;
        std::size_t pos = 0;
        while(pos + 8 <= b_.size())
        {
            const uint32_t n = b_[pos + 4] | (b_[pos + 5] << 8) | (b_[pos + 6] << 16) | (static_cast<uint32_t>(b_[pos + 7]) << 24);
            if(b_[pos + 3] == command) found.assign(b_.begin() + pos + 8, b_.begin() + pos + 8 + n);
            pos += 8 + n;
        }
        b_.clear();
        return found;
    }
private:
    std::mutex m_;
    std::vector<uint8_t> b_;
};

/** @brief Append a 32-bit value little-endian. */
static void le32(std::vector<uint8_t>& v, uint32_t x) { for(int i = 0; i < 4; ++i) v.push_back(static_cast<uint8_t>(x >> (8 * i))); }

/**
 * @brief Create channel `name` on connection `c`.
 *
 * @return its server channel ID
 */
static uint32_t channel(PVAConnection& c, const std::string& name)
{
    std::vector<uint8_t> p = { 1, 0 };
    le32(p, 0x10);
    p.push_back(static_cast<uint8_t>(name.size()));
    p.insert(p.end(), name.begin(), name.end());
    assert(c.handleCreateChannel(p.data(), static_cast<uint32_t>(p.size())));
    for(std::unordered_map<uint32_t, ChannelContext>::const_iterator it = c.channels.begin(); it != c.channels.end(); ++it)
        if(it->second.channelName == name) return it->first;
    assert(false);
    return 0;
}

/** @brief An empty pvRequest (everything). */
static std::vector<uint8_t> pvRequest()
{
    // structure { field { } }: no options
    return { 0x80, 0x00, 0x01, 0x05, 'f', 'i', 'e', 'l', 'd', 0x80, 0x00, 0x00 };
}

/** @brief Checks: type. */
static void testType()
{
    TypeDef t;
    ntndarray::buildType(t);
    std::vector<uint8_t> buf(8192);
    BufferWriter w(buf.data(), buf.size());
    assert(Serialization::writeFieldDesc(w, t.root()));
    BufferReader r(buf.data(), w.position());
    pvawire::IntrospectionCache cache;
    std::shared_ptr<pvawire::WireField> f;
    assert(pvawire::readFieldDesc(r, cache, f) && f);
    assert(f->code == 0x80 && f->id == "epics:nt/NTNDArray:1.0");

    const char* names[] = { "value", "codec", "compressedSize", "uncompressedSize", "dimension", "uniqueId",
                            "dataTimeStamp", "attribute", "descriptor", "alarm", "timeStamp", "display" };
    assert(f->fields.size() == 12);
    for(int i = 0; i < 12; ++i)
        assert(f->fields[i].first == names[i]);

    const pvawire::WireField& value = *f->fields[0].second;
    assert(value.code == 0x81 && value.fields.size() == 11);
    assert(value.fields[5].first == "ubyteValue" && value.fields[5].second->code == 0x2C);
    assert(value.fields[6].first == "ushortValue" && value.fields[6].second->code == 0x2D);
    assert(value.fields[10].first == "doubleValue" && value.fields[10].second->code == 0x4B);
    assert(f->fields[1].second->fields[1].first == "parameters" && f->fields[1].second->fields[1].second->code == 0x82);
    assert(f->fields[4].second->code == 0x88 && f->fields[4].second->element->id == "dimension_t");
    assert(f->fields[7].second->element->id == "epics:nt/NTAttribute:1.0");
    assert(f->fields[7].second->element->fields[1].second->code == 0x82);

    // pvData numbering: value 1, codec 2 (name 3, parameters 4), sizes 5-6,
    // dimension 7, uniqueId 8, dataTimeStamp 9-12, attribute 13,
    // descriptor 14, alarm 15-18, timeStamp 19-22, display 23-28.
    assert(t.find("value")->offset == 1);
    assert(t.find("codec.parameters")->offset == 4);
    assert(t.find("dimension")->offset == 7);
    assert(t.find("uniqueId")->offset == 8);
    assert(t.find("attribute")->offset == 13);
    assert(t.find("descriptor")->offset == 14);
    assert(t.find("display.units")->offset == 28);
    std::puts("  type layout and change-set numbering match the NTNDArray standard");
}

/**
 * @brief Reference for section 7: the simulation's original per-element
 *        encoding.
 *
 * Level 0..255 as the element type, integers scaled to their range.
 */
static void refEncode(uint8_t* p, uint8_t code, unsigned level)
{
    const unsigned width = pvDataElementWidth(code);
    uint64_t v;
    if((code & 0xE0) == 0x40)
    {
        if(width == 4) { float f = level / 255.0f; uint32_t r; std::memcpy(&r, &f, 4); v = r; }
        else           { double d = level / 255.0; std::memcpy(&v, &d, 8); }
    }
    else if((code & 0xE0) == 0x00) { p[0] = level >= 128 ? 1 : 0; return; }
    else
    {
        const bool isUnsigned = (code & 0x04) != 0;
        const unsigned bits = 8 * width - (isUnsigned ? 0 : 1);
        v = bits >= 64 ? static_cast<uint64_t>(level) << 56
                       : static_cast<uint64_t>(level) * ((1ull << bits) - 1) / 255u;
    }
    for(unsigned i = 0; i < width; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}

/** @brief Checks: the simulated image pattern. */
static void checkSimulationPattern()
{
    const char* ftvl[] = { "UCHAR", "CHAR", "SHORT", "USHORT", "LONG", "ULONG",
                           "INT64", "UINT64", "FLOAT", "DOUBLE" };
    const char* dims[] = { "300 3", "1024", "7 3 2" };
    PVDatabase db;
    PARASIOC ioc(db);
    std::vector<DBRecordDef> defs;
    for(const char* t : ftvl)
        for(const char* d : dims)
        {
            DBRecordDef def;
            def.type = "ndarray";
            def.name = std::string("SIM:") + t + ":" + d;
            def.fields["DTYP"] = "Simulation"; def.fields["FTVL"] = t; def.fields["DIMS"] = d;
            defs.push_back(def);
        }
    assert(ioc.loadRecords(defs));

    unsigned checked = 0;
    for(const DBRecordDef& def : defs)
        for(unsigned frame = 1; frame <= 70; ++frame)   // 4*70 > 256: level wraps
        {
            assert(ioc.processRecord(def.name));
            db.withRecord(def.name, [&](const PVRecord& r)
            {
                const PVValue::Node* u = r.value.find("value");
                const PVValue::Node& member = u->children.at(u->unionSelector);
                std::vector<int32_t> shape;
                const PVValue::Node* d = r.value.find("dimension");
                for(const PVValue::Node& e : d->structureArrayValue) shape.push_back(e.children.at("size").int32Value);
                std::size_t count = 1;
                for(int32_t n : shape) count *= static_cast<std::size_t>(n);
                const unsigned bytes = pvDataElementWidth(member.elementCode);
                std::vector<uint8_t> expect(count * bytes);
                for(std::size_t i = 0; i < count; ++i)
                {
                    const std::size_t x = i % shape[0], y = i / shape[0];
                    refEncode(&expect[i * bytes], member.elementCode,
                              static_cast<unsigned>((x + y + 4u * frame) & 0xFF));
                }
                assert(member.rawBytes == expect);
                assert(r.value.find("uniqueId")->int32Value == static_cast<int32_t>(frame));
            });
            ++checked;
        }
    std::printf("  simulation pattern: %u frames over %zu type/shape combinations match the reference\n",
                checked, defs.size());
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    testType();

    assert(PARAS_registerRecordDeviceDriver());
    assert(PARAS_loadDeviceSupportDBD(PARAS_DEFAULT_DBD));

    PVDatabase db;
    PARASIOC ioc(db);
    std::vector<DBRecordDef> defs(3);
    defs[0].type = "ndarray"; defs[0].name = "CAM:SOFT";
    defs[0].fields["DTYP"] = "Soft Channel"; defs[0].fields["FTVL"] = "USHORT"; defs[0].fields["DIMS"] = "4 3";
    defs[1].type = "ndarray"; defs[1].name = "CAM:SIM";
    defs[1].fields["DTYP"] = "Simulation"; defs[1].fields["FTVL"] = "UCHAR"; defs[1].fields["DIMS"] = "8 2";
    defs[2].type = "ndarray"; defs[2].name = "CAM:BIG";
    defs[2].fields["DTYP"] = "Soft Channel"; defs[2].fields["FTVL"] = "USHORT"; defs[2].fields["DIMS"] = "1024 1024";
    assert(ioc.loadRecords(defs));

    db.withRecord("CAM:SOFT", [](const PVRecord& r)
    {
        assert(r.value.find("value")->unionSelector == "ushortValue");
        assert(ntndarray::elementCount(r.value) == 12 && ntndarray::dimensionProduct(r.value) == 12);
        assert(r.maxArrayElements == 12);
    });
    std::puts("  ndarray record from FTVL/DIMS/NELM");

    PVDatabase& database = db;
    CaptureSocket socket;
    PVAConnection c(&socket, database, ioc);

    // ---- 4. GET of a 2 MB frame --------------------------------------------------
    {
        std::vector<uint8_t> pixels(1024 * 1024 * 2);
        for(std::size_t i = 0; i < pixels.size(); ++i) pixels[i] = static_cast<uint8_t>(i * 7);
        db.withRecord("CAM:BIG", [&](PVRecord& r)
        {
            ntndarray::Frame f;
            f.elementCode = 0x25; f.data = pixels.data(); f.bytes = pixels.size(); f.dims = { 1024, 1024 }; f.uniqueId = 77;
            assert(ntndarray::setFrame(r.value, f));
        });
        const uint32_t sid = channel(c, "CAM:BIG");
        std::vector<uint8_t> p; le32(p, sid); le32(p, 0x31); p.push_back(0x08);
        std::vector<uint8_t> req = pvRequest(); p.insert(p.end(), req.begin(), req.end());
        assert(c.handleGet(p.data(), static_cast<uint32_t>(p.size())));
        socket.takeLast(0x0A);
        std::vector<uint8_t> g; le32(g, sid); le32(g, 0x31); g.push_back(0x00);
        assert(c.handleGet(g.data(), static_cast<uint32_t>(g.size())));
        std::vector<uint8_t> reply = socket.takeLast(0x0A);
        assert(reply.size() > pixels.size());
        BufferReader in(reply.data(), reply.size());
        uint32_t ioid; uint8_t sub, st;
        assert(pvawire::readLE32(in, ioid) && ioid == 0x31 && in.readU8(sub) && in.readU8(st) && st == 0xFF);
        const TypeDef* type = 0;
        db.withRecord("CAM:BIG", [&](const PVRecord& r) { type = &r.type; });
        BitSet changed; PVValue v;
        assert(Serialization::readBitSet(in, changed) && Serialization::readGenericPVValue(in, *type, changed, v));
        const PVValue::Node* u = v.find("value");
        assert(u->unionSelector == "ushortValue");
        assert(u->children.at("ushortValue").rawBytes == pixels);
        assert(v.find("uniqueId")->int32Value == 77);
        assert(ntndarray::dimensionProduct(v) == 1024 * 1024);
    }
    std::puts("  GET of a 1024x1024 ushort frame (2 MB) round-trips");

    // ---- 5. Client writes through the IOC ------------------------------------------
    {
        std::vector<uint8_t> frame(12 * 2);
        for(std::size_t i = 0; i < frame.size(); ++i) frame[i] = static_cast<uint8_t>(i);
        PVValue v;
        ntndarray::Frame f;
        f.elementCode = 0x25; f.data = frame.data(); f.bytes = frame.size(); f.dims = { 4, 3 }; f.uniqueId = 5;
        assert(ntndarray::setFrame(v, f));
        assert(ioc.put("CAM:SOFT", v));
        db.withRecord("CAM:SOFT", [&](const PVRecord& r)
        {
            assert(r.value.find("value")->children.at("ushortValue").rawBytes == frame);
            assert(r.value.find("uncompressedSize")->int64Value == 24);
        });

        PVValue bad = v;                                   // data no longer match the dimensions
        PVValue::Node& d = bad.ensureNode("dimension")->structureArrayValue[0].children["size"];
        d.int32Value = 5;
        assert(!ioc.put("CAM:SOFT", bad));

        std::vector<uint8_t> tooBig(13 * 2);              // 13 elements > NELM 12
        PVValue big;
        f.data = tooBig.data(); f.bytes = tooBig.size(); f.dims = { 13 };
        assert(ntndarray::setFrame(big, f));
        assert(!ioc.put("CAM:SOFT", big));
        db.withRecord("CAM:SOFT", [&](const PVRecord& r)  // rejected writes rolled back
        {
            assert(r.value.find("value")->children.at("ushortValue").rawBytes == frame);
        });
    }
    std::puts("  client write: valid frame accepted; mismatched dimensions and NELM overflow rejected");

    // ---- 6. Simulation device ---------------------------------------------------------
    {
        std::vector<uint8_t> first, second;
        assert(ioc.processRecord("CAM:SIM"));
        db.withRecord("CAM:SIM", [&](const PVRecord& r)
        {
            first = r.value.find("value")->children.at("ubyteValue").rawBytes;
            assert(r.value.find("uniqueId")->int32Value == 1);
            const PVValue::Node& a = r.value.find("attribute")->structureArrayValue.at(0);
            assert(a.children.at("name").stringValue == "SimFrame");
            assert(a.children.at("value").children.at("").int32Value == 1);
        });
        assert(ioc.processRecord("CAM:SIM"));
        db.withRecord("CAM:SIM", [&](const PVRecord& r)
        {
            second = r.value.find("value")->children.at("ubyteValue").rawBytes;
            assert(r.value.find("uniqueId")->int32Value == 2);
        });
        assert(first.size() == 16 && second.size() == 16 && first != second);
        assert(first[1] == static_cast<uint8_t>(first[0] + 1));   // gradient along x
    }
    std::puts("  simulation: new frame per processing with uniqueId and attribute");

    // ---- 7. Simulation pattern against the reference encoding --------------------------
    checkSimulationPattern();

    std::puts("NTNDArrayTest: PASS (type, numbering, record, 2 MB GET, client writes, simulation, pattern)");
    return 0;
}
