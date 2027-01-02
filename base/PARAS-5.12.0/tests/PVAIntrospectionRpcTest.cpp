// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVAIntrospectionRpcTest.cpp
 * @brief GET_FIELD (pvinfo) and RPC (pvcall, pvlist \<server>) at message
 *        level.
 *
 *  1. CREATE_CHANNEL accepts records, the "server" channel and registered
 *     RPC services; unknown names get no channel.
 *  2. GET_FIELD returns the full type or one sub-field; errors carry a status.
 *  3. RPC INIT is accepted only on RPC channels; request IDs must be unique.
 *  4. "server" channel: op=channels lists records and services; op=info.
 *  5. A registered service receives pvcall-style NTURI arguments.
 *  6. Arguments sent with the client type cache (0xFD define, 0xFE reuse).
 *  7. Sizes >= 254 are encoded correctly (300-element array, 300-char string).
 *  8. The DESTROY flag ends an RPC request.
 */
#include "PVA/PVAConnection.h"
#include "PVA/PVARpc.h"
#include "PVA/PVAWire.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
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

    /**
     * @brief Payload of the last frame with this command; clears the capture.
     */
    std::vector<uint8_t> takeLast(uint8_t command)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<uint8_t> found;
        std::size_t pos = 0;
        while(pos + 8 <= bytes_.size())
        {
            const uint32_t size = bytes_[pos + 4] | (bytes_[pos + 5] << 8) |
                                  (bytes_[pos + 6] << 16) | (static_cast<uint32_t>(bytes_[pos + 7]) << 24);
            if(bytes_[pos + 3] == command)
                found.assign(bytes_.begin() + pos + 8, bytes_.begin() + pos + 8 + size);
            pos += 8 + size;
        }
        bytes_.clear();
        return found;
    }

private:
    std::mutex mutex_;
    std::vector<uint8_t> bytes_;
};

/** @brief An IProcessVariable with no PVs. */
class NoService : public IProcessVariable
{
public:
    bool get(const std::string&, PVSnapshot&) override { return false; }
    bool put(const std::string&, const PVValue&) override { return false; }
};

/** @brief pvcall-style service: returns a + b. */
class AddService : public IRpcService
{
public:
    bool call(const PVValue& args, TypeDef& type, PVValue& result, std::string& error) override
    {
        std::string a, b;
        if(!rpcArgument(args, "a", a) || !rpcArgument(args, "b", b))
        {
            error = "arguments a and b are required";
            return false;
        }
        rpcResultDouble(std::strtod(a.c_str(), 0) + std::strtod(b.c_str(), 0), type, result);
        return true;
    }
};

/** @brief Returns 300 strings, the last one 300 characters long. */
class BigService : public IRpcService
{
public:
    bool call(const PVValue&, TypeDef& type, PVValue& result, std::string&) override
    {
        std::vector<std::string> values;
        for(int i = 0; i < 299; ++i)
            values.push_back("item" + std::to_string(i));
        values.push_back(std::string(300, 'x'));
        rpcResultStringArray(values, type, result);
        return true;
    }
};

// ---- Message builders ---------------------------------------------------------
/** @brief Append a 32-bit value little-endian. */
static void le32(std::vector<uint8_t>& v, uint32_t x) { for(int i = 0; i < 4; ++i) v.push_back(static_cast<uint8_t>(x >> (8 * i))); }
/** @brief Append a pvData string. */
static void str(std::vector<uint8_t>& v, const std::string& s) { v.push_back(static_cast<uint8_t>(s.size())); v.insert(v.end(), s.begin(), s.end()); }

/**
 * @brief Create channel `name` with client ID `clientID`.
 *
 * @return its server channel ID
 */
static uint32_t createChannel(PVAConnection& c, uint32_t clientID, const std::string& name)
{
    std::vector<uint8_t> p;
    p.push_back(1); p.push_back(0);   // one channel (uint16 LE)
    le32(p, clientID);
    str(p, name);
    assert(c.handleCreateChannel(p.data(), static_cast<uint32_t>(p.size())));
    for(std::unordered_map<uint32_t, ChannelContext>::const_iterator it = c.channels.begin(); it != c.channels.end(); ++it)
        if(it->second.channelName == name)
            return it->first;
    return 0;
}

/** @brief Send GET_FIELD for `field` and return the reply. */
static std::vector<uint8_t> getField(PVAConnection& c, CaptureSocket& s, uint32_t sid, uint32_t ioid, const std::string& sub)
{
    std::vector<uint8_t> p;
    le32(p, sid); le32(p, ioid); str(p, sub);
    assert(c.handleGetField(p.data(), static_cast<uint32_t>(p.size())));
    return s.takeLast(0x11);
}

/** @brief NTURI as sent by pvcall: { scheme, path, query { args... } }. */
static void nturi(const std::vector<std::pair<std::string, std::string> >& query, TypeDef& type, PVValue& value)
{
    type = TypeDef(Struct, "epics:nt/NTURI:1.0");
    type.addField(type.root(), String, "scheme");
    type.addField(type.root(), String, "path");
    TypeDef::Field* q = type.addStruct(type.root(), "query");
    for(std::size_t i = 0; i < query.size(); ++i)
        type.addField(q, String, query[i].first);
    type.assignOffsets();
    value = PVValue();
    value.setString("scheme", "pva");
    for(std::size_t i = 0; i < query.size(); ++i)
        value.setString("query." + query[i].first, query[i].second);
}

static std::vector<uint8_t> rpc(PVAConnection& c, CaptureSocket& s, uint32_t sid, uint32_t ioid, uint8_t sub,
                                const std::vector<uint8_t>& args = std::vector<uint8_t>())
{
    std::vector<uint8_t> p;
    le32(p, sid); le32(p, ioid); p.push_back(sub);
    p.insert(p.end(), args.begin(), args.end());
    assert(c.handleRpc(p.data(), static_cast<uint32_t>(p.size())));
    return s.takeLast(0x14);
}

/** @brief RPC arguments as a structure of strings. */
static std::vector<uint8_t> encodeArgs(const std::vector<std::pair<std::string, std::string> >& query)
{
    TypeDef type; PVValue value;
    nturi(query, type, value);
    std::vector<uint8_t> buf(4096);
    BufferWriter w(buf.data(), buf.size());
    assert(pvawire::writeFieldWithType(w, type, value));
    buf.resize(w.position());
    return buf;
}

/**
 * @brief Reads ioid, (subcommand), status; returns true for OK and leaves `in`
 *        at the body.
 */
static bool status(BufferReader& in, bool hasSubcommand, std::string* message = 0)
{
    uint32_t ioid; uint8_t sub, type;
    assert(pvawire::readLE32(in, ioid));
    if(hasSubcommand) assert(in.readU8(sub));
    assert(in.readU8(type));
    if(type == 0xFF) return true;
    std::string text, callTree;
    assert(pvawire::readString(in, text) && pvawire::readString(in, callTree));
    if(message) *message = text;
    return type == 0;
}

/**
 * @brief Send the RPC INIT.
 *
 * @return true when it succeeded
 */
static bool rpcInit(PVAConnection& c, CaptureSocket& s, uint32_t sid, uint32_t ioid)
{
    std::vector<uint8_t> r = rpc(c, s, sid, ioid, 0x08);
    BufferReader in(r.data(), r.size());
    return status(in, true);
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    PVDatabase db;
    {
        PVRecord r;
        r.name = "TEST:AI";
        r.type = TypeDef(Struct, "epics:nt/NTScalar:1.0");
        r.type.addField(r.type.root(), Float64, "value");
        TypeDef::Field* alarm = r.type.addStruct(r.type.root(), "alarm", "alarm_t");
        r.type.addField(alarm, Int32, "severity");
        r.type.assignOffsets();
        r.value.setFloat64("value", 1.5);
        assert(db.add(std::move(r)));
    }
    static AddService add;
    static BigService big;
    assert(RpcServiceRegistry::registerService("TEST:ADD", &add));
    assert(RpcServiceRegistry::registerService("TEST:BIG", &big));
    assert(!RpcServiceRegistry::registerService("server", &add));   // reserved
    assert(!RpcServiceRegistry::registerService("TEST:ADD", &add)); // duplicate

    NoService service;
    CaptureSocket socket;
    PVAConnection c(&socket, db, service);

    // 1. Channels
    const uint32_t ai = createChannel(c, 1, "TEST:AI");
    const uint32_t srv = createChannel(c, 2, "server");
    const uint32_t addCh = createChannel(c, 3, "TEST:ADD");
    const uint32_t bigCh = createChannel(c, 4, "TEST:BIG");
    assert(ai && srv && addCh && bigCh);
    assert(createChannel(c, 5, "TEST:MISSING") == 0);
    socket.takeLast(0x07);

    // 2. GET_FIELD
    {
        std::vector<uint8_t> r = getField(c, socket, ai, 0x100, "");
        BufferReader in(r.data(), r.size());
        assert(status(in, false));
        pvawire::IntrospectionCache cache;
        std::shared_ptr<pvawire::WireField> f;
        assert(pvawire::readFieldDesc(in, cache, f) && f);
        assert(f->code == 0x80 && f->id == "epics:nt/NTScalar:1.0");
        assert(f->fields.size() == 2 && f->fields[0].first == "value" && f->fields[0].second->code == 0x43);
        assert(f->fields[1].first == "alarm" && f->fields[1].second->code == 0x80);
        assert(f->fields[1].second->fields[0].second->code == 0x22);
    }
    {
        std::vector<uint8_t> r = getField(c, socket, ai, 0x101, "value");
        BufferReader in(r.data(), r.size());
        assert(status(in, false));
        pvawire::IntrospectionCache cache;
        std::shared_ptr<pvawire::WireField> f;
        assert(pvawire::readFieldDesc(in, cache, f) && f && f->code == 0x43);
    }
    {
        std::string message;
        std::vector<uint8_t> r = getField(c, socket, ai, 0x102, "nope");
        BufferReader in(r.data(), r.size());
        assert(!status(in, false, &message) && message.find("nope") != std::string::npos);
        r = getField(c, socket, srv, 0x103, "");
        BufferReader in2(r.data(), r.size());
        assert(!status(in2, false));
        r = getField(c, socket, 0xDEAD, 0x104, "");
        BufferReader in3(r.data(), r.size());
        assert(!status(in3, false));
    }
    std::puts("  GET_FIELD: full type, sub-field, unknown field, RPC channel, unknown channel");

    // 3. RPC INIT
    {
        std::vector<uint8_t> r = rpc(c, socket, ai, 0x200, 0x08);
        BufferReader in(r.data(), r.size());
        assert(!status(in, true));                      // a record is not an RPC channel
        r = rpc(c, socket, srv, 0x201, 0x08);
        BufferReader ok(r.data(), r.size());
        assert(status(ok, true));
        r = rpc(c, socket, addCh, 0x201, 0x08);         // same request ID again
        BufferReader dup(r.data(), r.size());
        assert(!status(dup, true));
        assert(rpcInit(c, socket, addCh, 0x202));
    }

    // 4. server channel
    {
        std::vector<uint8_t> r = rpc(c, socket, srv, 0x201, 0x00, encodeArgs({{"op", "channels"}}));
        BufferReader in(r.data(), r.size());
        assert(status(in, true));
        pvawire::IntrospectionCache cache;
        PVValue v;
        assert(pvawire::readFieldWithType(in, cache, v));
        const PVValue::Node* names = v.find("value");
        assert(names && names->kind == PVValue::Kind::StringArray);
        const std::vector<std::string>& n = names->stringArrayValue;
        assert(n.size() == 3 && n[0] == "TEST:ADD" && n[1] == "TEST:AI" && n[2] == "TEST:BIG");

        r = rpc(c, socket, srv, 0x201, 0x00, encodeArgs({{"op", "info"}}));
        BufferReader info(r.data(), r.size());
        assert(status(info, true));
        assert(pvawire::readFieldWithType(info, cache, v));
        assert(v.find("version") && v.find("version")->stringValue == "PARAS V17");

        std::string message;
        r = rpc(c, socket, srv, 0x201, 0x00, encodeArgs({{"op", "bogus"}}));
        BufferReader bad(r.data(), r.size());
        assert(!status(bad, true, &message) && message.find("bogus") != std::string::npos);
    }
    std::puts("  server channel: op=channels, op=info, unsupported op");

    // 5. Registered service, pvcall style
    {
        std::vector<uint8_t> r = rpc(c, socket, addCh, 0x202, 0x00, encodeArgs({{"a", "2"}, {"b", "3.5"}}));
        BufferReader in(r.data(), r.size());
        assert(status(in, true));
        pvawire::IntrospectionCache cache;
        PVValue v;
        assert(pvawire::readFieldWithType(in, cache, v));
        assert(v.find("value") && v.find("value")->float64Value == 5.5);

        std::string message;
        r = rpc(c, socket, addCh, 0x202, 0x00, encodeArgs({{"a", "2"}}));
        BufferReader err(r.data(), r.size());
        assert(!status(err, true, &message) && message.find("required") != std::string::npos);
    }

    // 6. Client type cache: 0xFD defines key 7, 0xFE reuses it.
    {
        std::vector<uint8_t> full = encodeArgs({{"a", "10"}, {"b", "1"}});
        std::vector<uint8_t> defined;
        defined.push_back(0xFD); defined.push_back(7); defined.push_back(0);
        defined.insert(defined.end(), full.begin(), full.end());
        std::vector<uint8_t> r = rpc(c, socket, addCh, 0x202, 0x00, defined);
        BufferReader in(r.data(), r.size());
        assert(status(in, true));

        // Data only, after a reference to key 7. The type ends where the data
        // begins; re-encode just the values to find that point.
        TypeDef type; PVValue value;
        nturi({{"a", "4"}, {"b", "4"}}, type, value);
        std::vector<uint8_t> desc(1024), data(1024);
        BufferWriter dw(desc.data(), desc.size()), vw(data.data(), data.size());
        assert(pvawire::writeFieldDesc(dw, *type.root()) && pvawire::writeValue(vw, *type.root(), &value.root));
        std::vector<uint8_t> reused;
        reused.push_back(0xFE); reused.push_back(7); reused.push_back(0);
        reused.insert(reused.end(), data.begin(), data.begin() + vw.position());
        r = rpc(c, socket, addCh, 0x202, 0x00, reused);
        BufferReader in2(r.data(), r.size());
        assert(status(in2, true));
        pvawire::IntrospectionCache cache;
        PVValue v;
        assert(pvawire::readFieldWithType(in2, cache, v) && v.find("value")->float64Value == 8.0);
    }
    std::puts("  service call with NTURI arguments; client type cache (0xFD/0xFE)");

    // 7. Sizes >= 254
    {
        assert(rpcInit(c, socket, bigCh, 0x300));
        std::vector<uint8_t> r = rpc(c, socket, bigCh, 0x300, 0x00, encodeArgs({}));
        BufferReader in(r.data(), r.size());
        assert(status(in, true));
        pvawire::IntrospectionCache cache;
        PVValue v;
        assert(pvawire::readFieldWithType(in, cache, v));
        const std::vector<std::string>& n = v.find("value")->stringArrayValue;
        assert(n.size() == 300 && n[299].size() == 300 && n[0] == "item0");
    }
    std::puts("  sizes >= 254: 300-element array, 300-character string");

    // 8. DESTROY flag ends the request.
    {
        std::vector<uint8_t> r = rpc(c, socket, addCh, 0x202, 0x10, encodeArgs({{"a", "1"}, {"b", "1"}}));
        BufferReader in(r.data(), r.size());
        assert(status(in, true));
        r = rpc(c, socket, addCh, 0x202, 0x00, encodeArgs({{"a", "1"}, {"b", "1"}}));
        BufferReader gone(r.data(), r.size());
        assert(!status(gone, true));
    }

    std::puts("PVAIntrospectionRpcTest: PASS (GET_FIELD, RPC, server channel, type cache, large sizes)");
    return 0;
}
