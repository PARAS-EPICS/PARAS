// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file MonitorChangedSetTest.cpp
 * @brief Monitor changed sets.
 *
 *  1. Serialization::buildDiffBitSet() marks exactly the leaf fields whose
 *     value differs (scalars, strings, arrays, NaN-safe doubles) and never a
 *     structure bit; equal values give an empty set.
 *  2. MonitorOutbox: the changed bits of a late (out-of-order) post are not
 *     lost - merged into the pending update, or carried to the next one when
 *     the newer update was already taken for sending.
 *  3. Through PVAConnection: after a plain PUT and a PUT_GET, the monitor
 *     event names value AND the alarm and timeStamp fields that record
 *     processing changed (the client only wrote value). Regression test for
 *     paras_stress.sh "monitor updates carry value but not timeStamp".
 */
#include "PVA/PVAConnection.h"
#include "PVA/PVAWire.h"
#include "PVA/MonitorOutbox.h"
#include "PVA/Serialization.h"

#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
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

    /**
     * @brief Payloads of every complete frame with this command (frames kept).
     */
    std::vector<std::vector<uint8_t> > all(uint8_t command)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<std::vector<uint8_t> > found;
        std::size_t pos = 0;
        while(pos + 8 <= bytes_.size())
        {
            const uint32_t size = bytes_[pos + 4] | (bytes_[pos + 5] << 8) |
                                  (bytes_[pos + 6] << 16) | (static_cast<uint32_t>(bytes_[pos + 7]) << 24);
            if(pos + 8 + size > bytes_.size()) break;
            if(bytes_[pos + 3] == command)
                found.push_back(std::vector<uint8_t>(bytes_.begin() + pos + 8, bytes_.begin() + pos + 8 + size));
            pos += 8 + size;
        }
        return found;
    }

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
 * @brief Merges the write, then does what record processing does: value above
 *        10 raises a MAJOR alarm, and every processing stamps a new time.
 */
class ProcessingService : public IProcessVariable
{
public:
    /**
     * @brief A service that processes records on put, with time stamps from
     *        1000 s.
     */
    explicit ProcessingService(PVDatabase& db) : db_(db), stamp_(1000) {}
    bool get(const std::string&, PVSnapshot&) override { return false; }
    bool put(const std::string& name, const PVValue& value) override
    {
        return db_.withRecord(name, [&](PVRecord& r)
        {
            r.value.mergeFrom(value);
            const bool high = r.value.find("value")->float64Value > 10.0;
            r.value.setInt32("alarm.severity", high ? 2 : 0);
            r.value.setString("alarm.message", high ? "HIHI" : "");
            r.value.setInt64("timeStamp.secondsPastEpoch", ++stamp_);
        });
    }
private:
    PVDatabase& db_;
    int64_t stamp_;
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


static TypeDef scalarType()
{
    TypeDef t(Struct, "epics:nt/NTScalar:1.0");
    t.addField(t.root(), Float64, "value");
    TypeDef::Field* alarm = t.addStruct(t.root(), "alarm", "alarm_t");
    t.addField(alarm, Int32, "severity");
    t.addField(alarm, Int32, "status");
    t.addField(alarm, String, "message");
    TypeDef::Field* ts = t.addStruct(t.root(), "timeStamp", "time_t");
    t.addField(ts, Int64, "secondsPastEpoch");
    t.addField(ts, Int32, "nanoseconds");
    t.addField(t.root(), DoubleArray, "samples");
    t.assignOffsets();
    return t;
}

/** @brief An NTScalar value for the tests. */
static PVValue scalarValue()
{
    PVValue v;
    v.setFloat64("value", 1.0);
    v.setInt32("alarm.severity", 0);
    v.setInt32("alarm.status", 0);
    v.setString("alarm.message", "");
    v.setInt64("timeStamp.secondsPastEpoch", 1000);
    v.setInt32("timeStamp.nanoseconds", 0);
    v.setDoubleArray("samples", { 1.0, 2.0 });
    return v;
}

/** @brief The BitSet offset of field `path`. */
static uint32_t bit(const TypeDef& t, const char* path) { return t.find(path)->offset; }

/** @brief The bits set in a BitSet, in order. */
static std::vector<uint32_t> bits(const BitSet& b)
{
    std::vector<uint32_t> out;
    for(uint32_t i = 0; i < b.size(); ++i) if(b.test(i)) out.push_back(i);
    return out;
}

/** @brief Checks: diff. */
static void testDiff()
{
    const TypeDef t = scalarType();
    const PVValue before = scalarValue();

    { BitSet c; assert(Serialization::buildDiffBitSet(t, before, before, c)); assert(c.empty()); }

    { PVValue after = before;
      after.setInt32("alarm.severity", 2);
      after.setInt64("timeStamp.secondsPastEpoch", 1001);
      BitSet c; assert(Serialization::buildDiffBitSet(t, before, after, c));
      assert((bits(c) == std::vector<uint32_t>{ bit(t, "alarm.severity"), bit(t, "timeStamp.secondsPastEpoch") }));
      assert(!c.test(bit(t, "alarm")) && !c.test(bit(t, "timeStamp")));   // never a structure bit
    }

    { PVValue after = before;                        // one array element
      after.setDoubleArray("samples", { 1.0, 3.0 });
      BitSet c; Serialization::buildDiffBitSet(t, before, after, c);
      assert((bits(c) == std::vector<uint32_t>{ bit(t, "samples") })); }

    { PVValue a = before, b = before;                 // NaN == NaN, 0.0 != -0.0
      a.setFloat64("value", std::numeric_limits<double>::quiet_NaN());
      b.setFloat64("value", std::numeric_limits<double>::quiet_NaN());
      BitSet c; Serialization::buildDiffBitSet(t, a, b, c); assert(c.empty());
      a.setFloat64("value", 0.0); b.setFloat64("value", -0.0);
      Serialization::buildDiffBitSet(t, a, b, c);
      assert((bits(c) == std::vector<uint32_t>{ bit(t, "value") })); }

    { PVValue after = before;                         // ORs into an existing set
      after.setString("alarm.message", "HIHI");
      BitSet c; c.set(bit(t, "value"));
      Serialization::buildDiffBitSet(t, before, after, c);
      assert((bits(c) == std::vector<uint32_t>{ bit(t, "value"), bit(t, "alarm.message") })); }

    std::puts("  diff: leaf bits only, arrays, NaN-safe, ORs into the given set");
}

/** @brief Checks: outbox carry. */
static void testOutboxCarry()
{
    const TypeDef t = scalarType();
    MonitorKey k; k.serverChannelID = 1; k.requestID = 2;
    BitSet valueBit; valueBit.set(bit(t, "value"));
    BitSet alarmBit; alarmBit.set(bit(t, "alarm.severity"));
    PVValue v = scalarValue();
    MonitorOutbox::Update u;

    { // late post while the newer update is still pending: bits merged
        MonitorOutbox outbox;
        outbox.post(k, t, v, valueBit, 20);
        outbox.post(k, t, v, alarmBit, 10);           // older, arrives late
        assert(outbox.next(u)); outbox.finished();
        assert(u.sequence == 20);                     // newest value kept
        assert(u.changed.test(bit(t, "value")) && u.changed.test(bit(t, "alarm.severity")));
        assert(outbox.idle());
    }
    { // late post after the newer update was taken: carried to the next one
        MonitorOutbox outbox;
        outbox.post(k, t, v, valueBit, 20);
        assert(outbox.next(u)); outbox.finished();
        assert(!u.changed.test(bit(t, "alarm.severity")));
        outbox.post(k, t, v, alarmBit, 10);           // late: no event of its own
        assert(outbox.idle());
        outbox.post(k, t, v, valueBit, 30);
        assert(outbox.next(u)); outbox.finished();
        assert(u.sequence == 30 && u.changed.test(bit(t, "alarm.severity")));
        outbox.post(k, t, v, valueBit, 40);           // carried bits used once
        assert(outbox.next(u)); outbox.finished();
        assert(!u.changed.test(bit(t, "alarm.severity")));
    }
    std::puts("  outbox: late changed bits merged into pending or carried to the next update");
}

/**
 * @brief Changed set of the newest monitor event (0x0D, subcommand 0x00) sent
 *        so far; waits for `count` events.
 */
static BitSet monitorChanged(CaptureSocket& socket, std::size_t count)
{
    for(int i = 0; i < 2000; ++i)
    {
        std::vector<std::vector<uint8_t> > events = socket.all(0x0D);
        std::vector<std::vector<uint8_t> > data;
        for(const std::vector<uint8_t>& e : events)
            if(e.size() > 5 && e[4] == 0x00) data.push_back(e);
        if(data.size() >= count)
        {
            BufferReader in(data[count - 1].data(), data[count - 1].size());
            uint32_t id; uint8_t sub; BitSet changed;
            assert(pvawire::readLE32(in, id) && in.readU8(sub) && Serialization::readBitSet(in, changed));
            return changed;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    assert(!"monitor event not sent");
    return BitSet();
}

/** @brief Checks: put publishes processing changes. */
static void testPutPublishesProcessingChanges()
{
    PVDatabase db;
    {
        PVRecord r;
        r.name = "T:AI";
        r.type = scalarType();
        r.value = scalarValue();
        assert(db.add(std::move(r)));
    }
    const TypeDef* t = nullptr;
    db.withRecord("T:AI", [&](const PVRecord& r) { t = &r.type; });

    ProcessingService service(db);
    CaptureSocket socket;
    {
        PVAConnection c(&socket, db, service);
        const uint32_t sid = channel(c, "T:AI");
        const uint32_t monitorID = 0x70;
        c.channels[sid].monitors[monitorID] = false;
        assert(c.handleMonitorStart(sid, monitorID));
        monitorChanged(socket, 1);                            // initial full event

        const uint32_t valueBit = bit(*t, "value");
        auto expectProcessingBits = [&](const BitSet& changed)
        {
            assert(changed.test(valueBit));
            assert(changed.test(bit(*t, "alarm.severity")));
            assert(changed.test(bit(*t, "alarm.message")));
            assert(changed.test(bit(*t, "timeStamp.secondsPastEpoch")));
            assert(!changed.test(bit(*t, "alarm.status")));            // unchanged fields stay out
            assert(!changed.test(bit(*t, "samples")));
        };

        // Plain PUT of value = 15.3: INIT, then the value with changed set {value}.
        { Enc e(false); e.head(sid, 0x50, 0x08); e.pvRequest("value");
          assert(c.handlePut(e.b.data(), static_cast<uint32_t>(e.b.size()))); }
        { Enc e(false); e.head(sid, 0x50, 0x00); e.size(1); e.u8(static_cast<uint8_t>(1u << valueBit)); e.d(15.3);
          assert(c.handlePut(e.b.data(), static_cast<uint32_t>(e.b.size()))); }
        expectProcessingBits(monitorChanged(socket, 2));

        // PUT_GET of value = 5: back to no alarm.
        { Enc e(false); e.head(sid, 0x51, 0x08); e.pvRequest("value");
          assert(c.handlePutGet(e.b.data(), static_cast<uint32_t>(e.b.size()))); }
        { Enc e(false); e.head(sid, 0x51, 0x00); e.size(1); e.u8(static_cast<uint8_t>(1u << valueBit)); e.d(5.0);
          assert(c.handlePutGet(e.b.data(), static_cast<uint32_t>(e.b.size()))); }
        expectProcessingBits(monitorChanged(socket, 3));
    }
    std::puts("  PUT and PUT_GET: monitor event carries value + alarm + timeStamp changes");
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    testDiff();
    testOutboxCarry();
    testPutPublishesProcessingChanges();
    std::puts("MonitorChangedSetTest: PASS (diff bitset, late-post bits kept, PUT/PUT_GET publish processing changes)");
    return 0;
}
