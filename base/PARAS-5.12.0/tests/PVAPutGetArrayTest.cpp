// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVAPutGetArrayTest.cpp
 * @brief PUT_GET (0x0C), ARRAY (0x0E) and big-endian clients at message level.
 *
 *  1. PUT_GET: INIT returns put and get types; PUT_GET writes and returns the
 *     processed value; GET_GET / GET_PUT read; a rejected put is an error.
 *  2. ARRAY: INIT selects the field from the pvRequest; GET with offset,
 *     count and stride; PUT extends the array; GET_LENGTH; SET_LENGTH;
 *     string arrays; a scalar field is refused.
 *  3. Big-endian: the same requests encoded big-endian (as a big-endian
 *     client sends them) decode correctly; replies stay little-endian.
 */
#include "PVA/PVAConnection.h"
#include "PVA/PVAWire.h"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

/** @brief An ITcpSocket that keeps what the connection sends. */
class CaptureSocket : public pva::osal::ITcpSocket
{
public:
    bool listen(uint16_t, int) override { return true; }
    pva::osal::ITcpSocket* accept() override { return nullptr; }
    int send(const uint8_t* data, std::size_t size) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        bytes_.insert(bytes_.end(), data, data + size);
        return static_cast<int>(size);
    }
    int receive(uint8_t*, std::size_t) override { return -1; }
    void setReceiveTimeoutSeconds(int) override {}
    void setSendTimeoutMilliseconds(int) override {}
    void shutdown() override {}
    void close() override {}

    std::vector<uint8_t> takeLast(uint8_t command, uint8_t* flags = 0)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<uint8_t> found;
        std::size_t pos = 0;
        while(pos + 8 <= bytes_.size())
        {
            const uint32_t size = bytes_[pos + 4] | (bytes_[pos + 5] << 8) |
                                  (bytes_[pos + 6] << 16) | (static_cast<uint32_t>(bytes_[pos + 7]) << 24);
            if(bytes_[pos + 3] == command)
            {
                found.assign(bytes_.begin() + pos + 8, bytes_.begin() + pos + 8 + size);
                if(flags) *flags = bytes_[pos + 2];
            }
            pos += 8 + size;
        }
        bytes_.clear();
        return found;
    }

private:
    std::mutex mutex_;
    std::vector<uint8_t> bytes_;
};

/**
 * @brief Writes merge into the database, like PARASIOC::put without processing.
 *
 * Writes to a record named in `reject` fail.
 */
class MergeService : public IProcessVariable
{
public:
    /** @brief A service on `db` that merges puts. */
    explicit MergeService(PVDatabase& db) : db_(db) {}
    bool get(const std::string&, PVSnapshot&) override { return false; }
    bool put(const std::string& name, const PVValue& value) override
    {
        if(name == reject) return false;
        return db_.withRecord(name, [&](PVRecord& r) { r.value.mergeFrom(value); });
    }
    std::string reject;
private:
    PVDatabase& db_;
};

// ---- Encoders for both byte orders -------------------------------------------
/** @brief Builds request payloads in either byte order. */
struct Enc
{
    bool big;
    std::vector<uint8_t> b;
    /** @brief Big- or little-endian. */
    explicit Enc(bool bigEndian) : big(bigEndian) {}
    /** @brief Append a byte. */
    void u8(uint8_t v) { b.push_back(v); }
    /** @brief Append 32 bits. */
    void u32(uint32_t v) { for(int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (big ? 8 * (3 - i) : 8 * i))); }
    /** @brief Append 64 bits. */
    void u64(uint64_t v) { for(int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>(v >> (big ? 8 * (7 - i) : 8 * i))); }
    /** @brief Append a double. */
    void d(double v) { uint64_t r; std::memcpy(&r, &v, 8); u64(r); }
    /** @brief Append a pvData size. */
    void size(uint32_t v) { if(v < 254) u8(static_cast<uint8_t>(v)); else { u8(254); u32(v); } }
    /** @brief Append a pvData string. */
    void str(const std::string& s) { size(static_cast<uint32_t>(s.size())); b.insert(b.end(), s.begin(), s.end()); }
    /**
     * @brief Append a request header: server channel ID, request ID,
     *        subcommand.
     */
    void head(uint32_t sid, uint32_t ioid, uint8_t sub) { u32(sid); u32(ioid); u8(sub); }
    /** @brief Append a pvRequest selecting `field`. */
    void pvRequest(const std::string& field)
    {
        // structure { field { <field> {} } } with no data
        u8(0x80); str(""); size(1); str("field"); u8(0x80); str(""); size(1); str(field); u8(0x80); str(""); size(0);
    }
};

/**
 * @brief Create channel `name` on connection `c`.
 *
 * @return its server channel ID
 */
static uint32_t channel(PVAConnection& c, const std::string& name)
{
    std::vector<uint8_t> p = { 1, 0, 0x10, 0, 0, 0 };
    p.push_back(static_cast<uint8_t>(name.size()));
    p.insert(p.end(), name.begin(), name.end());
    assert(c.handleCreateChannel(p.data(), static_cast<uint32_t>(p.size())));
    for(std::unordered_map<uint32_t, ChannelContext>::const_iterator it = c.channels.begin(); it != c.channels.end(); ++it)
        if(it->second.channelName == name)
            return it->first;
    assert(false);
    return 0;
}

/**
 * @brief Reply header check: request ID (little-endian), subcommand, status.
 */
static bool ok(const std::vector<uint8_t>& r, BufferReader& in, uint32_t ioid, std::string* message = 0)
{
    uint32_t id; uint8_t sub, st;
    assert(pvawire::readLE32(in, id) && id == ioid);
    assert(in.readU8(sub) && in.readU8(st));
    (void)r;
    if(st == 0xFF) return true;
    std::string text, tree;
    assert(pvawire::readString(in, text) && pvawire::readString(in, tree));
    if(message) *message = text;
    return false;
}

/** @brief A double array from a reply. */
static std::vector<double> doubles(BufferReader& in)
{
    int64_t n = 0;
    assert(pvawire::readSize(in, n) && n >= 0);
    std::vector<double> v;
    for(int64_t i = 0; i < n; ++i)
    {
        uint64_t raw; double d;
        assert(pvawire::readLE64(in, raw));
        std::memcpy(&d, &raw, 8);
        v.push_back(d);
    }
    return v;
}

/** @brief Run the command `args` and return what it printed. */
static void run(bool big)
{
    PVDatabase db;
    {
        PVRecord r;
        r.name = "T:AI";
        r.type = TypeDef(Struct, "epics:nt/NTScalar:1.0");
        r.type.addField(r.type.root(), Float64, "value");
        r.type.assignOffsets();
        r.value.setFloat64("value", 1.0);
        assert(db.add(std::move(r)));
    }
    {
        PVRecord r;
        r.name = "T:WF";
        r.type = TypeDef(Struct, "epics:nt/NTScalarArray:1.0");
        r.type.addField(r.type.root(), DoubleArray, "value");
        r.type.assignOffsets();
        r.value.setDoubleArray("value", { 0, 1, 2, 3 });
        assert(db.add(std::move(r)));
    }
    {
        PVRecord r;
        r.name = "T:SA";
        r.type = TypeDef(Struct, "epics:nt/NTScalarArray:1.0");
        r.type.addField(r.type.root(), StringArray, "value");
        r.type.assignOffsets();
        r.value.setStringArray("value", { "x" });
        assert(db.add(std::move(r)));
    }
    MergeService service(db);
    CaptureSocket socket;
    PVAConnection c(&socket, db, service);
    const uint32_t ai = channel(c, "T:AI"), wf = channel(c, "T:WF"), sa = channel(c, "T:SA");
    socket.takeLast(0x07);
    c.endian = big ? Endian::Big : Endian::Little;   // as set from the message header

    auto putGet = [&](const Enc& e) { assert(c.handlePutGet(e.b.data(), static_cast<uint32_t>(e.b.size()))); uint8_t f = 0; std::vector<uint8_t> r = socket.takeLast(0x0C, &f); assert((f & 0x80) == 0); return r; };
    auto array = [&](const Enc& e) { assert(c.handleArray(e.b.data(), static_cast<uint32_t>(e.b.size()))); uint8_t f = 0; std::vector<uint8_t> r = socket.takeLast(0x0E, &f); assert((f & 0x80) == 0); return r; };

    // ---- 1. PUT_GET --------------------------------------------------------------
    { Enc e(big); e.head(ai, 0x50, 0x08); e.pvRequest("value");
      std::vector<uint8_t> r = putGet(e); BufferReader in(r.data(), r.size());
      assert(ok(r, in, 0x50));
      pvawire::IntrospectionCache cache; std::shared_ptr<pvawire::WireField> put, get;
      assert(pvawire::readFieldDesc(in, cache, put) && put && put->code == 0x80);
      assert(pvawire::readFieldDesc(in, cache, get) && get && get->code == 0x80); }
    { // PUT_GET value = 42: changed set {value}, then the double
      uint32_t bit = 0;
      db.withRecord("T:AI", [&](PVRecord& rec) { bit = rec.type.find("value")->offset; });
      Enc e(big); e.head(ai, 0x50, 0x00); e.size(1); e.u8(static_cast<uint8_t>(1u << bit)); e.d(42.0);
      std::vector<uint8_t> r = putGet(e); BufferReader in(r.data(), r.size());
      assert(ok(r, in, 0x50));
      const TypeDef* t = nullptr; db.withRecord("T:AI", [&](const PVRecord& rec) { t = &rec.type; });
      BitSet changed; PVValue v;
      assert(Serialization::readBitSet(in, changed) && Serialization::readGenericPVValue(in, *t, changed, v));
      assert(v.find("value")->float64Value == 42.0); }
    { Enc e(big); e.head(ai, 0x50, 0x40);                  // GET_GET
      std::vector<uint8_t> r = putGet(e); BufferReader in(r.data(), r.size());
      assert(ok(r, in, 0x50)); }
    { service.reject = "T:AI";
      uint32_t bit = 0; db.withRecord("T:AI", [&](PVRecord& rec) { bit = rec.type.find("value")->offset; });
      Enc e(big); e.head(ai, 0x50, 0x00); e.size(1); e.u8(static_cast<uint8_t>(1u << bit)); e.d(7.0);
      std::vector<uint8_t> r = putGet(e); BufferReader in(r.data(), r.size());
      std::string m; assert(!ok(r, in, 0x50, &m) && m.find("rejected") != std::string::npos);
      service.reject.clear(); }

    // ---- 2. ARRAY ----------------------------------------------------------------
    { Enc e(big); e.head(wf, 0x60, 0x08); e.pvRequest("value");
      std::vector<uint8_t> r = array(e); BufferReader in(r.data(), r.size());
      assert(ok(r, in, 0x60));
      pvawire::IntrospectionCache cache; std::shared_ptr<pvawire::WireField> f;
      assert(pvawire::readFieldDesc(in, cache, f) && f && f->code == 0x4B); }
    { // PUT [7,8,9] at offset 2 onto [0,1,2,3] -> [0,1,7,8,9]
      Enc e(big); e.head(wf, 0x60, 0x00); e.size(2); e.size(1); e.size(3); e.d(7); e.d(8); e.d(9);
      std::vector<uint8_t> r = array(e); BufferReader in(r.data(), r.size()); assert(ok(r, in, 0x60)); }
    { // GET offset 1, count 0 (to end), stride 2 -> [1,8]
      Enc e(big); e.head(wf, 0x60, 0x40); e.size(1); e.size(0); e.size(2);
      std::vector<uint8_t> r = array(e); BufferReader in(r.data(), r.size()); assert(ok(r, in, 0x60));
      assert(doubles(in) == std::vector<double>({ 1, 8 })); }
    { Enc e(big); e.head(wf, 0x60, 0x04);                  // GET_LENGTH -> 5
      std::vector<uint8_t> r = array(e); BufferReader in(r.data(), r.size()); assert(ok(r, in, 0x60));
      int64_t n = 0; assert(pvawire::readSize(in, n) && n == 5); }
    { Enc e(big); e.head(wf, 0x60, 0x80); e.size(2);       // SET_LENGTH 2
      std::vector<uint8_t> r = array(e); BufferReader in(r.data(), r.size()); assert(ok(r, in, 0x60));
      const PVValue::Node* n = nullptr; std::vector<double> now;
      db.withRecord("T:WF", [&](const PVRecord& rec) { n = rec.value.find("value"); now = n->doubleArrayValue; });
      assert(now == std::vector<double>({ 0, 1 })); }
    { Enc e(big); e.head(sa, 0x61, 0x08); e.pvRequest("value");
      std::vector<uint8_t> r = array(e); BufferReader in(r.data(), r.size()); assert(ok(r, in, 0x61));
      Enc p(big); p.head(sa, 0x61, 0x00); p.size(1); p.size(1); p.size(2); p.str("a"); p.str("b");
      r = array(p); BufferReader in2(r.data(), r.size()); assert(ok(r, in2, 0x61));
      std::vector<std::string> now;
      db.withRecord("T:SA", [&](const PVRecord& rec) { now = rec.value.find("value")->stringArrayValue; });
      assert(now == std::vector<std::string>({ "x", "a", "b" })); }
    { Enc e(big); e.head(ai, 0x62, 0x08); e.pvRequest("value");   // scalar field
      std::vector<uint8_t> r = array(e); BufferReader in(r.data(), r.size());
      std::string m; assert(!ok(r, in, 0x62, &m) && m.find("not an array") != std::string::npos); }
    { Enc e(big); e.head(wf, 0x60, 0x50); e.size(0); e.size(0); e.size(1);   // GET + DESTROY
      std::vector<uint8_t> r = array(e); BufferReader in(r.data(), r.size()); assert(ok(r, in, 0x60));
      Enc again(big); again.head(wf, 0x60, 0x04);
      r = array(again); BufferReader in2(r.data(), r.size()); assert(!ok(r, in2, 0x60)); }

    // ---- 3. GET_FIELD in this byte order -------------------------------------------
    { Enc e(big); e.u32(ai); e.u32(0x70); e.str("value");
      assert(c.handleGetField(e.b.data(), static_cast<uint32_t>(e.b.size())));
      std::vector<uint8_t> r = socket.takeLast(0x11); BufferReader in(r.data(), r.size());
      uint32_t id; uint8_t st; assert(pvawire::readLE32(in, id) && id == 0x70 && in.readU8(st) && st == 0xFF); }
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    run(false);
    std::puts("  little-endian: PUT_GET (init, put-get, get-get, rejected), ARRAY (init, put, get, length, set length, strings, scalar refused, destroy)");
    run(true);
    std::puts("  big-endian requests: same operations and GET_FIELD; replies little-endian");
    std::puts("PVAPutGetArrayTest: PASS (PUT_GET, ARRAY, big-endian clients)");
    return 0;
}
