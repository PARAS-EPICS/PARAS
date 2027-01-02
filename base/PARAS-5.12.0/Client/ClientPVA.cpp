// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ClientPVA.cpp
 * @brief PARAS client core: the pvAccess provider.
 *
 *   search      UDP search requests (PVASearchRequest) to the address list
 *               and broadcast port; per channel an immediate first search,
 *               then every 30 ms doubling to caMaxSearchPeriod. The client
 *               binds a known UDP port and names it as the response port, so
 *               any EPICS server can answer.
 *   circuits    one TCP connection per server (address:port), shared by its
 *               channels. Handshake: the server's byte-order control message
 *               and validation request; the client answers with its buffer
 *               size, introspection registry size, QoS and the "anonymous"
 *               authentication (with null initial data); the server confirms
 *               with CONNECTION_VALIDATED. Segmented messages are reassembled.
 *   Secure PVA  with a usable EPICS_PVA_TLS_KEYCHAIN (OpenSSL builds), the
 *               searches ask for "tls" and "tcp"; a server answering "tls"
 *               gets a TLS 1.3 circuit (a separate circuit from a plain one
 *               to the same address). The handshake verifies the server's
 *               certificate against the keychain's CA certificates; a
 *               certificate naming a status PV is admitted only once that
 *               PV says GOOD (checked through a signed OCSP response, as the
 *               server checks ours: PVA/Spva/CertStatusMonitor), and the
 *               circuit is closed if it turns BAD (revoked, expired). The
 *               client then answers the validation with "x509" when it has
 *               a certificate and the server offers it.
 *   connect     CREATE_CHANNEL, then a GET of the whole structure for its
 *               type and metadata; the channel is connected when that
 *               arrives, and its monitors are (re)established.
 *   requests    each request has its own ioid: INIT with a pvRequest
 *               (field()), then the operation, then DESTROY_REQUEST.
 *               get    = GET of the whole structure;
 *               put    = PUT of one field, chosen by the value: "value"
 *                        (an enum_t value: "value.index", by index or choice);
 *               monitor= MONITOR of the whole structure; updates carry a
 *                        changed-bitset and only those fields, merged into
 *                        the subscription's complete copy before delivery;
 *               rpc    = RPC with a structure argument and result.
 *   liveness    ECHO after 15 s without traffic; a circuit silent for
 *               connectionTimeout is dropped. The client's probe carries a
 *               marker ("PARAScli" and a counter); an ECHO bringing it back
 *               is the answer. Any other ECHO is the server's own liveness
 *               probe and is answered with the same bytes: servers close
 *               connections whose probes go unanswered (PARAS after about
 *               60 s of silence). Telling them apart by content, not by
 *               timing, keeps crossing probes from deadlocking. An ECHO
 *               bringing back, within 5 s, the bytes just answered is that
 *               answer bouncing (a server that took it for a new probe) and
 *               is not answered again: no endless ECHO ping-pong. The client
 *               probes at 60 % of the connection timeout (18 s by default,
 *               at least 2 s before it), after a server's 15 s probe, so the
 *               two rarely cross. A dropped circuit, or a
 *               DESTROY_CHANNEL from the server, puts its channels back to
 *               searching; they reconnect by themselves.
 *
 * Byte order: the server's byte-order message decides how each message is
 * read. PARAS and EPICS servers on x86 and ARM use little-endian; a
 * big-endian server is refused with an error (the shared PVA codec reads
 * little-endian), so its channels stay disconnected rather than misread.
 *
 * One context mutex guards all state; sends use the circuit's own mutex;
 * callbacks are called with no lock held.
 */

#include "ParasClient.h"
#include "ClientInternal.h"

#include "BufferReader.h"
#include "BufferWriter.h"
#include "OSALMutex.h"
#include "OSALSocket.h"
#include "OSALTask.h"
#include "PVASearchRequest.h"
#include "PVASearchResponse.h"
#include "PVAWire.h"
#include "PVValue.h"
#include "Spva/SpvaBuild.h"
#if PARAS_SPVA_CLIENT
#include "Spva/CertStatusMonitor.h"
#include "Spva/TlsContext.h"
#include "Spva/TlsSocket.h"
#endif

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>
#include <sstream>

namespace paras {
namespace client {

namespace osal = pva::osal;
using pvawire::WireField;

// ===========================================================================
// Structure (pvAccess values of any type)
// ===========================================================================

/** @brief A Structure's data: its layout (from the server) and its value. */
struct Structure::Impl
{
    std::shared_ptr<WireField> type;
    PVValue::Node node;
};

namespace {

const char* const kConditions[] = {
    "NO_ALARM", "READ", "WRITE", "HIHI", "HIGH", "LOLO", "LOW", "STATE",
    "COS", "COMM", "TIMEOUT", "HWLIMIT", "CALC", "SCAN", "LINK", "SOFT",
    "BAD_SUB", "UDF", "DISABLE", "SIMM", "READ_ACCESS", "WRITE_ACCESS" };

/**
 * @brief PARAS_CLIENT_DEBUG=1: connection events and liveness probes on stderr.
 */
bool debugEnabled()
{
    static const bool on = std::getenv("PARAS_CLIENT_DEBUG") != 0 && std::getenv("PARAS_CLIENT_DEBUG")[0] != '0';
    return on;
}
#define PVA_CLIENT_DEBUG(...) do { if(debugEnabled()) { std::fprintf(stderr, "[paras pva client] " __VA_ARGS__); std::fputc('\n', stderr); } } while(0)

/** @brief Monotonic time in seconds. */
double now()
{
    using namespace std::chrono;
    return duration_cast<duration<double> >(steady_clock::now().time_since_epoch()).count();
}

/** @brief One path element: "name" or "name[index]". */
struct Step
{
    std::string name;
    bool indexed;
    std::size_t index;
};

/**
 * @brief Split a field path such as "alarm.severity" or "arr[2].x" into steps:
 *        a member name, optionally with an array index.
 */
bool splitPath(const std::string& path, std::vector<Step>& steps)
{
    steps.clear();
    if(path.empty())
        return true;
    std::size_t start = 0;
    while(start <= path.size())
    {
        std::size_t end = path.find('.', start);
        if(end == std::string::npos)
            end = path.size();
        std::string part = path.substr(start, end - start);
        if(part.empty())
            return false;
        Step s;
        s.indexed = false;
        s.index = 0;
        const std::size_t open = part.find('[');
        if(open != std::string::npos)
        {
            const std::size_t close = part.find(']', open);
            if(close == std::string::npos || close != part.size() - 1)
                return false;
            char* stop = 0;
            const unsigned long i = std::strtoul(part.c_str() + open + 1, &stop, 10);
            if(stop != part.c_str() + close)
                return false;
            s.indexed = true;
            s.index = i;
            part = part.substr(0, open);
        }
        s.name = part;
        steps.push_back(s);
        start = end + 1;
        if(end == path.size())
            break;
    }
    return true;
}

/** @brief The member `name` of a structure description, or null. */
const WireField* member(const WireField& f, const std::string& name)
{
    for(std::size_t i = 0; i < f.fields.size(); ++i)
        if(f.fields[i].first == name)
            return f.fields[i].second.get();
    return 0;
}

/**
 * @brief Field type and value at `path`; the type is null where the wire did
 *        not describe it (inside variants).
 */
bool locate(const WireField* type, const PVValue::Node* node, const std::string& path,
            const WireField*& outType, const PVValue::Node*& outNode)
{
    std::vector<Step> steps;
    if(!node || !splitPath(path, steps))
        return false;
    for(std::size_t k = 0; k < steps.size(); ++k)
    {
        const Step& s = steps[k];
        if(node->kind == PVValue::Kind::Variant)
        {
            std::map<std::string, PVValue::Node>::const_iterator v = node->children.find(std::string());
            if(v == node->children.end())
                return false;
            node = &v->second;
            type = 0;
        }
        if(node->kind == PVValue::Kind::Union)
        {
            if(s.name != node->unionSelector)
                return false;
        }
        std::map<std::string, PVValue::Node>::const_iterator it = node->children.find(s.name);
        if(it == node->children.end())
            return false;
        node = &it->second;
        type = type ? member(*type, s.name) : 0;
        if(s.indexed)
        {
            if(node->kind != PVValue::Kind::StructureArray || s.index >= node->structureArrayValue.size())
                return false;
            node = &node->structureArrayValue[s.index];
            type = type ? type->element.get() : 0;
        }
    }
    outType = type;
    outNode = node;
    return true;
}

/** @brief Bytes per element of a pvData array type code. */
unsigned elementWidth(uint8_t code)
{
    switch(code)
    {
    case 0x00: case 0x20: case 0x24: return 1;
    case 0x21: case 0x25: return 2;
    case 0x22: case 0x26: case 0x42: return 4;
    default: return 8;
    }
}

/**
 * @brief One element of a raw array as a double, by its pvAccess type code.
 */
double rawElement(uint8_t code, const uint8_t* p)
{
    switch(code)
    {
    case 0x00: return p[0] ? 1.0 : 0.0;
    case 0x20: return static_cast<int8_t>(p[0]);
    case 0x24: return p[0];
    case 0x21: { int16_t v; std::memcpy(&v, p, 2); return v; }
    case 0x25: { uint16_t v; std::memcpy(&v, p, 2); return v; }
    case 0x22: { int32_t v; std::memcpy(&v, p, 4); return v; }
    case 0x26: { uint32_t v; std::memcpy(&v, p, 4); return v; }
    case 0x23: { int64_t v; std::memcpy(&v, p, 8); return static_cast<double>(v); }
    case 0x27: { uint64_t v; std::memcpy(&v, p, 8); return static_cast<double>(v); }
    case 0x42: { float v; std::memcpy(&v, p, 4); return v; }
    case 0x43: { double v; std::memcpy(&v, p, 8); return v; }
    default: return 0.0;
    }
}

/**
 * @brief An enum: a structure with both index and choices (an "enum_t" type ID
 *        alone is not trusted: a server can send one without the members).
 */
bool isEnum(const PVValue::Node& node)
{
    return node.kind == PVValue::Kind::Structure && node.children.count("index") && node.children.count("choices");
}

/** @brief A scalar node as a number (bool, integer or double; 0 otherwise). */
double scalarNumber(const PVValue::Node& n)
{
    switch(n.kind)
    {
    case PVValue::Kind::Bool: return n.boolValue ? 1.0 : 0.0;
    case PVValue::Kind::Int32: return n.int32Value;
    case PVValue::Kind::Int64: return static_cast<double>(n.int64Value);
    case PVValue::Kind::Float64: return n.float64Value;
    case PVValue::Kind::String: return std::strtod(n.stringValue.c_str(), 0);
    default: return 0.0;
    }
}

/**
 * @brief A value node as the client API's Value (the type says signed or
 *        unsigned and the width).
 */
Value nodeValue(const WireField* type, const PVValue::Node& n)
{
    switch(n.kind)
    {
    case PVValue::Kind::Bool:
    case PVValue::Kind::Int32:
    case PVValue::Kind::Int64:
    case PVValue::Kind::Float64:
        return Value(scalarNumber(n));
    case PVValue::Kind::String:
        return Value(n.stringValue);
    case PVValue::Kind::StringArray:
        return Value(n.stringArrayValue);
    case PVValue::Kind::DoubleArray:
        return Value(n.doubleArrayValue);
    case PVValue::Kind::RawArray:
    {
        const unsigned w = elementWidth(n.elementCode);
        std::vector<double> out;
        out.reserve(n.rawBytes.size() / w);
        for(std::size_t i = 0; i + w <= n.rawBytes.size(); i += w)
            out.push_back(rawElement(n.elementCode, &n.rawBytes[i]));
        return Value(out);
    }
    case PVValue::Kind::Structure:
        if(isEnum(n))
        {
            const PVValue::Node& idx = n.children.find("index")->second;
            const PVValue::Node& ch = n.children.find("choices")->second;
            return Value::enumIndex(static_cast<int>(scalarNumber(idx)), ch.stringArrayValue);
        }
        return Value();
    case PVValue::Kind::Union:
    {
        std::map<std::string, PVValue::Node>::const_iterator it = n.children.find(n.unionSelector);
        return it == n.children.end() ? Value()
                                      : nodeValue(type ? member(*type, n.unionSelector) : 0, it->second);
    }
    case PVValue::Kind::Variant:
    {
        std::map<std::string, PVValue::Node>::const_iterator it = n.children.find(std::string());
        return it == n.children.end() ? Value() : nodeValue(0, it->second);
    }
    default:
        return Value();
    }
}

/**
 * @brief The pvData name of a scalar type code ("boolean", "int", "double"
 *        ...), as pvinfo prints it.
 */
std::string scalarTypeName(uint8_t code)
{
    switch(code)
    {
    case 0x00: return "boolean";
    case 0x20: return "int8";
    case 0x21: return "int16";
    case 0x22: return "int32";
    case 0x23: return "int64";
    case 0x24: return "uint8";
    case 0x25: return "uint16";
    case 0x26: return "uint32";
    case 0x27: return "uint64";
    case 0x42: return "float";
    case 0x43: return "double";
    case 0x60: case 0x83: return "string";
    default: return "unknown";
    }
}

/** @brief The pvData name of any type code ("structure", "union[]" ...). */
std::string fieldTypeName(const WireField& f)
{
    switch(f.code)
    {
    case 0x80: return "structure";
    case 0x81: return "union";
    case 0x82: return "any";
    case 0x88: case 0x89: return "structure[]";
    case 0x8A: return "union[]";
    case 0x8B: return "any[]";
    default: break;
    }
    if(f.code & 0x18)
        return scalarTypeName(f.code & ~0x18) + "[]";
    return scalarTypeName(f.code);
}

// ---- JSON ----------------------------------------------------------------

/** @brief Append `s` as a JSON string (quoted and escaped). */
void jsonString(std::string& out, const std::string& s)
{
    out += '"';
    for(std::size_t i = 0; i < s.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        switch(c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if(c < 0x20)
            {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            }
            else
                out += static_cast<char>(c);
        }
    }
    out += '"';
}

/** @brief Append `v` as a JSON number (null when not finite). */
void jsonNumber(std::string& out, double v)
{
    if(!std::isfinite(v))
    {
        out += "null";
        return;
    }
    char buf[40];
    if(v == std::floor(v) && std::fabs(v) < 9.007e15)
        std::snprintf(buf, sizeof buf, "%.0f", v);
    else
        std::snprintf(buf, sizeof buf, "%.17g", v);
    out += buf;
}

/**
 * @brief A value as JSON (paras-get -json): structures as objects, arrays as
 *        arrays, non-finite numbers as null.
 */
void jsonNode(std::string& out, const WireField* type, const PVValue::Node& n)
{
    switch(n.kind)
    {
    case PVValue::Kind::None: out += "null"; return;
    case PVValue::Kind::Bool: out += n.boolValue ? "true" : "false"; return;
    case PVValue::Kind::Int32: out += std::to_string(n.int32Value); return;
    case PVValue::Kind::Int64: out += std::to_string(n.int64Value); return;
    case PVValue::Kind::Float64: jsonNumber(out, n.float64Value); return;
    case PVValue::Kind::String: jsonString(out, n.stringValue); return;
    case PVValue::Kind::StringArray:
        out += '[';
        for(std::size_t i = 0; i < n.stringArrayValue.size(); ++i)
        {
            if(i) out += ',';
            jsonString(out, n.stringArrayValue[i]);
        }
        out += ']';
        return;
    case PVValue::Kind::DoubleArray:
    case PVValue::Kind::RawArray:
    {
        const Value v = nodeValue(type, n);
        out += '[';
        for(std::size_t i = 0; i < v.numbers().size(); ++i)
        {
            if(i) out += ',';
            jsonNumber(out, v.numbers()[i]);
        }
        out += ']';
        return;
    }
    case PVValue::Kind::Structure:
    {
        out += '{';
        bool first = true;
        if(type && type->code == 0x80)
        {
            for(std::size_t i = 0; i < type->fields.size(); ++i)
            {
                std::map<std::string, PVValue::Node>::const_iterator it = n.children.find(type->fields[i].first);
                if(it == n.children.end())
                    continue;
                if(!first) out += ',';
                first = false;
                jsonString(out, it->first);
                out += ':';
                jsonNode(out, type->fields[i].second.get(), it->second);
            }
        }
        else
        {
            for(std::map<std::string, PVValue::Node>::const_iterator it = n.children.begin(); it != n.children.end(); ++it)
            {
                if(!first) out += ',';
                first = false;
                jsonString(out, it->first);
                out += ':';
                jsonNode(out, 0, it->second);
            }
        }
        out += '}';
        return;
    }
    case PVValue::Kind::StructureArray:
        out += '[';
        for(std::size_t i = 0; i < n.structureArrayValue.size(); ++i)
        {
            if(i) out += ',';
            jsonNode(out, type ? type->element.get() : 0, n.structureArrayValue[i]);
        }
        out += ']';
        return;
    case PVValue::Kind::Union:
    {
        std::map<std::string, PVValue::Node>::const_iterator it = n.children.find(n.unionSelector);
        if(it == n.children.end())
            out += "null";
        else
            jsonNode(out, type ? member(*type, n.unionSelector) : 0, it->second);
        return;
    }
    case PVValue::Kind::Variant:
    {
        std::map<std::string, PVValue::Node>::const_iterator it = n.children.find(std::string());
        if(it == n.children.end())
            out += "null";
        else
            jsonNode(out, 0, it->second);
        return;
    }
    }
    out += "null";
}

// ---- Encoding -------------------------------------------------------------

/** @brief A growing little-endian buffer. */
struct Out
{
    std::vector<uint8_t> b;
    /** @brief Append one byte. */
    void u8(uint8_t v) { b.push_back(v); }
    /** @brief Append a 16-bit value, little-endian. */
    void u16(uint16_t v) { u8(v & 0xFF); u8(v >> 8); }
    /** @brief Append a 32-bit value, little-endian. */
    void u32(uint32_t v) { for(int i = 0; i < 4; ++i) u8(static_cast<uint8_t>(v >> (8 * i))); }
    /** @brief Append a 64-bit value, little-endian. */
    void u64(uint64_t v) { for(int i = 0; i < 8; ++i) u8(static_cast<uint8_t>(v >> (8 * i))); }
    /** @brief Append a double, little-endian. */
    void f64(double v) { uint64_t u; std::memcpy(&u, &v, 8); u64(u); }
    /** @brief Append a float, little-endian. */
    void f32(float v) { uint32_t u; std::memcpy(&u, &v, 4); u32(u); }
    /**
     * @brief Append a pvData size (one byte below 254, else 0xFE and 4 bytes).
     */
    void size(std::size_t n)
    {
        if(n < 254)
            u8(static_cast<uint8_t>(n));
        else
        {
            u8(0xFE);
            u32(static_cast<uint32_t>(n));
        }
    }
    /** @brief Append a pvData string. */
    void str(const std::string& s) { size(s.size()); b.insert(b.end(), s.begin(), s.end()); }
    /** @brief Append raw bytes. */
    void bytes(const std::vector<uint8_t>& v) { b.insert(b.end(), v.begin(), v.end()); }
};

/** @brief pvRequest "field()": the whole structure. */
void writeWholeRequest(Out& o)
{
    o.u8(0x80); o.str(""); o.size(1);
    o.str("field"); o.u8(0x80); o.str(""); o.size(0);
}

/**
 * @brief pvRequest "record[queueSize=N]field()": the whole structure, and the
 *        server may queue N updates of this monitor.
 *
 * Type, then the value (the one string).
 */
void writeQueuedRequest(Out& o, unsigned queueSize)
{
    o.u8(0x80); o.str(""); o.size(2);
    o.str("field"); o.u8(0x80); o.str(""); o.size(0);
    o.str("record"); o.u8(0x80); o.str(""); o.size(1);
    o.str("_options"); o.u8(0x80); o.str(""); o.size(1);
    o.str("queueSize"); o.u8(0x60);
    o.str(std::to_string(queueSize));
}

/** @brief Write a number as the given scalar type (a put). */
bool encodeNumber(Out& o, uint8_t code, double v)
{
    switch(code)
    {
    case 0x00: o.u8(v != 0.0 ? 1 : 0); return true;
    case 0x20: o.u8(static_cast<uint8_t>(static_cast<int8_t>(std::lround(v)))); return true;
    case 0x24: o.u8(static_cast<uint8_t>(std::lround(v))); return true;
    case 0x21: o.u16(static_cast<uint16_t>(static_cast<int16_t>(std::lround(v)))); return true;
    case 0x25: o.u16(static_cast<uint16_t>(std::lround(v))); return true;
    case 0x22: o.u32(static_cast<uint32_t>(static_cast<int32_t>(std::llround(v)))); return true;
    case 0x26: o.u32(static_cast<uint32_t>(std::llround(v))); return true;
    case 0x23: o.u64(static_cast<uint64_t>(static_cast<int64_t>(std::llround(v)))); return true;
    case 0x27: o.u64(static_cast<uint64_t>(std::llround(v))); return true;
    case 0x42: o.f32(static_cast<float>(v)); return true;
    case 0x43: o.f64(v); return true;
    default: return false;
    }
}

/** @brief The data of a scalar or array field of type `code`, from a Value. */
bool encodeLeaf(Out& o, uint8_t code, const Value& v)
{
    if(code == 0x60 || code == 0x83)
    {
        o.str(v.toString());
        return true;
    }
    if(code & 0x18)
    {
        const uint8_t e = code & ~0x18;
        if((code & 0x18) != 0x08)
            return false;   // fixed and bounded arrays are not written
        if(e == 0x60)
        {
            if(v.kind() == Value::STRING)
            {
                o.size(v.strings().size());
                for(std::size_t i = 0; i < v.strings().size(); ++i)
                    o.str(v.strings()[i]);
            }
            else
            {
                o.size(v.numbers().size());
                for(std::size_t i = 0; i < v.numbers().size(); ++i)
                    o.str(Value(v.numbers()[i]).toString());
            }
            return true;
        }
        if(v.kind() == Value::STRING)
        {
            o.size(v.strings().size());
            for(std::size_t i = 0; i < v.strings().size(); ++i)
                if(!encodeNumber(o, e, std::strtod(v.strings()[i].c_str(), 0)))
                    return false;
            return true;
        }
        o.size(v.numbers().size());
        for(std::size_t i = 0; i < v.numbers().size(); ++i)
            if(!encodeNumber(o, e, v.numbers()[i]))
                return false;
        return true;
    }
    return encodeNumber(o, code, v.toDouble());
}

/** @brief FieldDesc of a WireField (for RPC arguments). */
bool encodeDesc(Out& o, const WireField& f)
{
    o.u8(f.code);
    if(f.code == 0x80 || f.code == 0x81)
    {
        o.str(f.id);
        o.size(f.fields.size());
        for(std::size_t i = 0; i < f.fields.size(); ++i)
        {
            o.str(f.fields[i].first);
            if(!encodeDesc(o, *f.fields[i].second))
                return false;
        }
        return true;
    }
    if(f.code == 0x88 || f.code == 0x89)
        return f.element && encodeDesc(o, *f.element);
    if(f.code == 0x82)
        return true;
    return (f.code & 0x18) == 0 || (f.code & 0x18) == 0x08;
}

/**
 * @brief Write the value of one field in the server's type; a field the caller
 *        did not set is sent with its default.
 */
bool encodeData(Out& o, const WireField& f, const PVValue::Node* n)
{
    static const PVValue::Node empty;
    if(n == 0)
        n = &empty;
    if(f.code == 0x80)
    {
        for(std::size_t i = 0; i < f.fields.size(); ++i)
        {
            std::map<std::string, PVValue::Node>::const_iterator it = n->children.find(f.fields[i].first);
            if(!encodeData(o, *f.fields[i].second, it == n->children.end() ? 0 : &it->second))
                return false;
        }
        return true;
    }
    if(f.code == 0x88)
    {
        o.size(n->structureArrayValue.size());
        for(std::size_t i = 0; i < n->structureArrayValue.size(); ++i)
        {
            o.u8(1);
            if(!encodeData(o, *f.element, &n->structureArrayValue[i]))
                return false;
        }
        return true;
    }
    if(f.code == 0x82)
    {
        o.u8(0xFF);   // empty variant
        return true;
    }
    if(f.code == 0x81)
        return false;
    return encodeLeaf(o, f.code, nodeValue(&f, *n));
}

// ---- Partial decoding (monitor and get updates) -----------------------------

/**
 * @brief Number of BitSet bits a field uses: 1 for a leaf, 1 plus its members'
 *        for a structure.
 */
std::size_t bitCount(const WireField& f)
{
    if(f.code != 0x80)
        return 1;
    std::size_t n = 1;
    for(std::size_t i = 0; i < f.fields.size(); ++i)
        n += bitCount(*f.fields[i].second);
    return n;
}

/** @brief Bit `k` of a received BitSet. */
bool bitAt(const std::vector<uint8_t>& bits, std::size_t k)
{
    return k / 8 < bits.size() && ((bits[k / 8] >> (k % 8)) & 1);
}

/** @brief True when any bit from `from` to `to` (exclusive) is set. */
bool anyBit(const std::vector<uint8_t>& bits, std::size_t from, std::size_t to)
{
    for(std::size_t k = from; k < to; ++k)
        if(bitAt(bits, k))
            return true;
    return false;
}

/**
 * @brief Reads the fields marked in `bits` into `node` (which keeps the
 *        others).
 */
bool readPartial(BufferReader& in, const WireField& f, pvawire::IntrospectionCache& cache,
                 const std::vector<uint8_t>& bits, std::size_t offset, PVValue::Node& node)
{
    if(bitAt(bits, offset))
        return pvawire::readValue(in, f, cache, node);
    if(f.code != 0x80)
        return true;
    node.kind = PVValue::Kind::Structure;
    std::size_t k = offset + 1;
    for(std::size_t i = 0; i < f.fields.size(); ++i)
    {
        const std::size_t n = bitCount(*f.fields[i].second);
        if(anyBit(bits, k, k + n) &&
           !readPartial(in, *f.fields[i].second, cache, bits, k, node.children[f.fields[i].first]))
            return false;
        k += n;
    }
    return true;
}

/** @brief Bit offset of the field at `path` (no array indices). */
bool fieldOffset(const WireField& f, const std::vector<Step>& steps, std::size_t at, std::size_t offset,
                 std::size_t& out, const WireField*& field)
{
    if(at == steps.size())
    {
        out = offset;
        field = &f;
        return true;
    }
    if(f.code != 0x80 || steps[at].indexed)
        return false;
    std::size_t k = offset + 1;
    for(std::size_t i = 0; i < f.fields.size(); ++i)
    {
        if(f.fields[i].first == steps[at].name)
            return fieldOffset(*f.fields[i].second, steps, at + 1, k, out, field);
        k += bitCount(*f.fields[i].second);
    }
    return false;
}

// ---- Reading helpers --------------------------------------------------------

/**
 * @brief One byte.
 *
 * @return false when the data ended
 */
bool readByte(BufferReader& in, uint8_t& v) { return in.readBytes(&v, 1); }

/** @brief A pvAccess status: OK (0xFF) or type, message and call tree. */
bool readStatus(BufferReader& in, Status& st)
{
    uint8_t type = 0;
    if(!readByte(in, type))
        return false;
    st = Status();
    if(type == 0xFF)
        return true;
    std::string message, callTree;
    if(!pvawire::readString(in, message) || !pvawire::readString(in, callTree))
        return false;
    if(type == 0)
        return true;
    st.ok = type == 1;              // a warning still succeeded
    st.code = type;
    st.message = message;
    return true;
}

/**
 * @brief A BitSet from a message: its size, then the bytes.
 *
 * @return false when the data ended or the size is impossible
 */
bool readBits(BufferReader& in, std::vector<uint8_t>& bits)
{
    int64_t n = 0;
    if(!pvawire::readSize(in, n) || n < 0 || static_cast<std::size_t>(n) > in.remaining())
        return false;
    bits.resize(static_cast<std::size_t>(n));
    return n == 0 || in.readBytes(&bits[0], bits.size());
}

/** @brief Data (the client API's view) from a normative-type structure. */
Data makeData(const std::shared_ptr<WireField>& type, const PVValue::Node& node)
{
    Data d;
    std::shared_ptr<Structure::Impl> impl(new Structure::Impl());
    impl->type = type;
    impl->node = node;
    d.structure = Structure(impl);
    const WireField* root = type.get();

    std::map<std::string, PVValue::Node>::const_iterator v = node.children.find("value");
    if(v != node.children.end())
        d.value = nodeValue(root ? member(*root, "value") : 0, v->second);

    const WireField* t = 0;
    const PVValue::Node* n = 0;
    if(locate(root, &node, "alarm", t, n))
    {
        const PVValue::Node* f = 0;
        if(locate(t, n, "severity", t, f))
            d.alarm.severity = static_cast<int>(scalarNumber(*f));
        if(locate(0, n, "message", t, f))
        {
            d.alarm.message = f->stringValue;
            d.alarm.status = 0;
            for(int i = 0; i < 22; ++i)
                if(d.alarm.message == kConditions[i])
                    d.alarm.status = i;
        }
        if(d.alarm.message.empty())
            d.alarm.message = d.alarm.severity == 0 ? "NO_ALARM" : "";
    }
    if(locate(root, &node, "timeStamp", t, n))
    {
        const PVValue::Node* f = 0;
        if(locate(0, n, "secondsPastEpoch", t, f))
            d.time.secondsPastEpoch = static_cast<int64_t>(scalarNumber(*f));
        if(locate(0, n, "nanoseconds", t, f))
            d.time.nanoseconds = static_cast<int32_t>(scalarNumber(*f));
    }
    const PVValue::Node* f = 0;
    if(locate(root, &node, "display.units", t, f)) d.display.units = f->stringValue;
    if(locate(root, &node, "display.description", t, f)) d.display.description = f->stringValue;
    if(locate(root, &node, "display.precision", t, f)) d.display.precision = static_cast<int>(scalarNumber(*f));
    if(locate(root, &node, "display.limitLow", t, f)) d.display.lowDisplay = scalarNumber(*f);
    if(locate(root, &node, "display.limitHigh", t, f)) d.display.highDisplay = scalarNumber(*f);
    if(locate(root, &node, "control.limitLow", t, f)) d.display.lowControl = scalarNumber(*f);
    if(locate(root, &node, "control.limitHigh", t, f)) d.display.highControl = scalarNumber(*f);
    if(locate(root, &node, "valueAlarm.lowAlarmLimit", t, f)) d.display.lowAlarm = scalarNumber(*f);
    if(locate(root, &node, "valueAlarm.lowWarningLimit", t, f)) d.display.lowWarning = scalarNumber(*f);
    if(locate(root, &node, "valueAlarm.highWarningLimit", t, f)) d.display.highWarning = scalarNumber(*f);
    if(locate(root, &node, "valueAlarm.highAlarmLimit", t, f)) d.display.highAlarm = scalarNumber(*f);
    if(d.value.kind() == Value::ENUM)
        d.display.enumStrings = d.value.strings();
    return d;
}

} // namespace

// ---- Structure methods --------------------------------------------------------

/** @brief An empty structure. */
Structure::Structure() : impl_() {}
/** @brief A structure with data `impl`. */
Structure::Structure(const std::shared_ptr<Impl>& impl) : impl_(impl) {}

Structure Structure::create(const std::string& typeId)
{
    std::shared_ptr<Impl> impl(new Impl());
    impl->type.reset(new WireField());
    impl->type->code = 0x80;
    impl->type->id = typeId;
    impl->node.kind = PVValue::Kind::Structure;
    return Structure(impl);
}

/** @brief True when the structure has no layout (nothing received or set). */
bool Structure::empty() const { return !impl_ || !impl_->type; }

std::string Structure::typeId(const std::string& path) const
{
    const WireField* t = 0;
    const PVValue::Node* n = 0;
    if(empty() || !locate(impl_->type.get(), &impl_->node, path, t, n) || !t)
        return std::string();
    return t->id;
}

/** @brief The member names of the structure at path, in type order. */
std::vector<std::string> Structure::fieldNames(const std::string& path) const
{
    std::vector<std::string> names;
    const WireField* t = 0;
    const PVValue::Node* n = 0;
    if(empty() || !locate(impl_->type.get(), &impl_->node, path, t, n))
        return names;
    if(t && t->code == 0x80)
        for(std::size_t i = 0; i < t->fields.size(); ++i)
            names.push_back(t->fields[i].first);
    else if(n->kind == PVValue::Kind::Structure)
        for(std::map<std::string, PVValue::Node>::const_iterator it = n->children.begin(); it != n->children.end(); ++it)
            names.push_back(it->first);
    return names;
}

/** @brief True when the structure has a field at `path`. */
bool Structure::has(const std::string& path) const
{
    const WireField* t = 0;
    const PVValue::Node* n = 0;
    return !empty() && locate(impl_->type.get(), &impl_->node, path, t, n);
}

std::string Structure::typeName(const std::string& path) const
{
    const WireField* t = 0;
    const PVValue::Node* n = 0;
    if(empty() || !locate(impl_->type.get(), &impl_->node, path, t, n))
        return std::string();
    return t ? fieldTypeName(*t) : std::string("unknown");
}

Value Structure::value(const std::string& path) const
{
    const WireField* t = 0;
    const PVValue::Node* n = 0;
    if(empty() || !locate(impl_->type.get(), &impl_->node, path, t, n))
        return Value();
    return nodeValue(t, *n);
}

std::size_t Structure::arraySize(const std::string& path) const
{
    const WireField* t = 0;
    const PVValue::Node* n = 0;
    if(empty() || !locate(impl_->type.get(), &impl_->node, path, t, n))
        return 0;
    return n->kind == PVValue::Kind::StructureArray ? n->structureArrayValue.size() : 0;
}

std::string Structure::toJson() const
{
    std::string out;
    if(empty())
        return "null";
    jsonNode(out, impl_->type.get(), impl_->node);
    return out;
}

namespace {

/**
 * @brief Deep copy of a type tree (types are shared between copies of values).
 */
std::shared_ptr<WireField> cloneType(const std::shared_ptr<WireField>& f)
{
    if(!f)
        return f;
    std::shared_ptr<WireField> c(new WireField(*f));
    for(std::size_t i = 0; i < c->fields.size(); ++i)
        c->fields[i].second = cloneType(c->fields[i].second);
    c->element = cloneType(c->element);
    return c;
}

} // namespace

/**
 * @brief Set the field at path, creating the structure members (and type) on
 *        the way as needed.
 *
 * A Structure shared with another copy is copied first, so values behave like
 * values.
 */
Structure& Structure::set(const std::string& path, const Value& value)
{
    std::vector<Step> steps;
    if(!splitPath(path, steps) || steps.empty())
        return *this;
    for(std::size_t k = 0; k < steps.size(); ++k)
        if(steps[k].indexed)
            return *this;   // structure arrays cannot be built
    if(empty())
        *this = create();
    else if(impl_.use_count() > 1)
    {
        std::shared_ptr<Impl> copy(new Impl(*impl_));
        copy->type = cloneType(copy->type);
        impl_ = copy;
    }
    WireField* t = impl_->type.get();
    PVValue::Node* n = &impl_->node;
    for(std::size_t k = 0; k + 1 < steps.size(); ++k)
    {
        WireField* next = const_cast<WireField*>(member(*t, steps[k].name));
        if(next == 0)
        {
            std::shared_ptr<WireField> s(new WireField());
            s->code = 0x80;
            t->fields.push_back(std::make_pair(steps[k].name, s));
            next = s.get();
        }
        if(next->code != 0x80)
            return *this;
        t = next;
        n = &n->children[steps[k].name];
        n->kind = PVValue::Kind::Structure;
    }
    const std::string& leaf = steps.back().name;
    std::shared_ptr<WireField> lt(new WireField());
    PVValue::Node ln;
    switch(value.kind())
    {
    case Value::NUMBER:
        if(value.size() == 1)
        {
            lt->code = 0x43;
            ln.kind = PVValue::Kind::Float64;
            ln.float64Value = value.numbers()[0];
        }
        else
        {
            lt->code = 0x4B;
            ln.kind = PVValue::Kind::DoubleArray;
            ln.doubleArrayValue = value.numbers();
        }
        break;
    case Value::STRING:
        if(value.size() == 1)
        {
            lt->code = 0x60;
            ln.kind = PVValue::Kind::String;
            ln.stringValue = value.strings()[0];
        }
        else
        {
            lt->code = 0x68;
            ln.kind = PVValue::Kind::StringArray;
            ln.stringArrayValue = value.strings();
        }
        break;
    case Value::ENUM:
    {
        lt->code = 0x80;
        lt->id = "enum_t";
        std::shared_ptr<WireField> idx(new WireField()), ch(new WireField());
        idx->code = 0x22;
        ch->code = 0x68;
        lt->fields.push_back(std::make_pair(std::string("index"), idx));
        lt->fields.push_back(std::make_pair(std::string("choices"), ch));
        ln.kind = PVValue::Kind::Structure;
        ln.children["index"].kind = PVValue::Kind::Int32;
        ln.children["index"].int32Value = value.index();
        ln.children["choices"].kind = PVValue::Kind::StringArray;
        ln.children["choices"].stringArrayValue = value.strings();
        break;
    }
    default:
        return *this;
    }
    bool replaced = false;
    for(std::size_t i = 0; i < t->fields.size(); ++i)
        if(t->fields[i].first == leaf)
        {
            t->fields[i].second = lt;
            replaced = true;
        }
    if(!replaced)
        t->fields.push_back(std::make_pair(leaf, lt));
    n->children[leaf] = ln;
    return *this;
}

/**
 * @brief Set the type id ("epics:nt/NTScalar:1.0" ...) of the structure at
 *        path.
 */
Structure& Structure::setTypeId(const std::string& path, const std::string& typeId)
{
    if(empty())
        *this = create();
    else if(impl_.use_count() > 1)
    {
        std::shared_ptr<Impl> copy(new Impl(*impl_));
        copy->type = cloneType(copy->type);
        impl_ = copy;
    }
    std::vector<Step> steps;
    if(!splitPath(path, steps))
        return *this;
    WireField* t = impl_->type.get();
    for(std::size_t k = 0; k < steps.size() && t; ++k)
        t = const_cast<WireField*>(member(*t, steps[k].name));
    if(t && t->code == 0x80)
        t->id = typeId;
    return *this;
}

// ===========================================================================
// Provider state
// ===========================================================================

namespace {

struct PVAChannel;
struct PVACircuit;

const uint8_t CMD_VALIDATION = 0x01;
const uint8_t CMD_ECHO = 0x02;
const uint8_t CMD_SEARCH_RESPONSE = 0x04;
const uint8_t CMD_CREATE_CHANNEL = 0x07;
const uint8_t CMD_DESTROY_CHANNEL = 0x08;
const uint8_t CMD_VALIDATED = 0x09;
const uint8_t CMD_GET = 0x0A;
const uint8_t CMD_PUT = 0x0B;
const uint8_t CMD_MONITOR = 0x0D;
const uint8_t CMD_DESTROY_REQUEST = 0x0F;
const uint8_t CMD_MESSAGE = 0x12;
const uint8_t CMD_RPC = 0x14;

const uint8_t SUB_INIT = 0x08;
const uint8_t SUB_DESTROY = 0x10;
const uint8_t SUB_START = 0x44;

const uint32_t kReceiveBufferSize = 1u << 20;

} // namespace

/**
 * @brief The pvAccess side of a Context: searches, the channels and the
 *        circuits (TCP or TLS connections to servers), and Secure PVA.
 */
struct Context::PVAImpl : std::enable_shared_from_this<Context::PVAImpl>
{
    /**
     * @brief A request waiting for its INIT or reply: its kind, ids, received
     *        type, callbacks and what to send.
     */
    struct Request
    {
        /** @brief What the request is. */
        enum Kind { META, GET, PUT, MONITOR, RPC } kind;
        uint32_t cid;
        uint32_t subid;
        bool initDone;
        std::shared_ptr<WireField> type;
        GetCallback get;
        PutCallback put;
        RpcCallback rpc;
        Value putValue;
        std::vector<std::pair<std::string, Value> > putFields;   ///< multi-field put
        Structure rpcArguments;
        unsigned queueSize;      ///< MONITOR: record[queueSize] (0: not sent)
        /** @brief A GET request with no ids yet. */
        Request() : kind(GET), cid(0), subid(0), initDone(false), queueSize(0) {}
    };

    Config config;
    osal::IMutex* mutex;
    osal::IUdpSocket* udp;
    uint16_t udpPort;
    osal::ITask* searchTask;
    std::atomic<bool> running;
    uint32_t nextCid, nextIoid, nextSubid;
    int32_t searchSequence;
    std::map<uint32_t, std::shared_ptr<PVAChannel> > channels;     ///< by cid
    std::map<std::string, std::shared_ptr<PVACircuit> > circuits;  ///< "address:port"
    std::vector<std::shared_ptr<PVACircuit> > deadCircuits;
    std::map<uint32_t, Request> requests;                          ///< by ioid
    std::vector<std::pair<std::string, uint16_t> > searchTargets;

    /* Secure PVA: the client TLS context (null: plain PVA only), its state
     * for Context::tlsDescription(), and the server certificates' status
     * monitor (made on first use, under `mutex`). */
#if PARAS_SPVA_CLIENT
    std::unique_ptr<paras::spva::TlsClientContext> tls;
    std::unique_ptr<paras::spva::CertStatusMonitor> statusMonitor;
#endif
    std::string tlsState;
    bool tlsActive;
    std::map<std::string, std::string> warned;                     ///< circuit key -> last warning

    /** @brief True when TLS is in use for this context. */
    bool tlsOn() const { return tlsActive; }
    /**
     * @brief One line on stderr when the reason a server cannot be used
     *        changes.
     */
    void warn(const std::string& key, const std::string& text);

    explicit PVAImpl(const Config& c);
    ~PVAImpl();
    void start();
    void stop();

    void searchLoop();
    void sendSearches(const std::vector<std::shared_ptr<PVAChannel> >& due);
    void onDatagram(const uint8_t* data, int len, const char* from);

    std::shared_ptr<PVACircuit> circuitFor(const std::string& address, uint16_t port, bool tls);
    void circuitReady(PVACircuit* circuit);
    void circuitDown(PVACircuit* circuit, const std::string& reason);
    void onMessage(PVACircuit* circuit, uint8_t command, const std::vector<uint8_t>& payload);

    /** @brief Under `mutex`. */
    uint32_t newIoid() { return nextIoid++; }
    void sendCreate(PVAChannel& ch);
    void startRequest(PVAChannel& ch, uint32_t ioid, const Request& r);
    void subscribeAll(PVAChannel& ch);
    void backToSearching(PVAChannel& ch, std::vector<std::function<void()> >& calls, double delay);
    void failRequests(uint32_t cid, const std::string& why, std::vector<std::function<void()> >& calls);
};

namespace {

typedef Context::PVAImpl Impl;

/**
 * @brief One TCP or TLS connection to a pvAccess server, shared by every
 *        channel on it; its own receive task.
 */
struct PVACircuit : std::enable_shared_from_this<PVACircuit>
{
    std::weak_ptr<Impl> ctx;
    std::string address;
    uint16_t port;
    bool tls;                   ///< Secure PVA circuit
    std::string key;            ///< "address:port", "tls/address:port"
    osal::ITcpSocket* plain;    ///< the TCP socket (owned by `socket` when TLS)
    osal::ITcpSocket* socket;   ///< what PVA frames go through
    osal::IMutex* sendMutex;
    osal::ITask* task;
    std::atomic<bool> stopping;
    std::atomic<bool> ready;
    double lastReceive;
    bool echoSent;          ///< probe sent in this silence (reset by any traffic)
    std::vector<uint8_t> probe;   ///< payload of our outstanding probe (empty: none)
    uint32_t probeCount;
    std::vector<uint8_t> answered;  ///< the last server probe answered ...
    double answeredAt;              ///< ... and when (bounces are not answered again)
    bool bigEndian;
    pvawire::IntrospectionCache cache;     ///< used by the circuit task only
    std::vector<uint8_t> segments;
    uint8_t segmentCommand;
    /**
     * @brief Secure PVA, set by the circuit task before `ready` (read under the
     *        context mutex):
     */
    ChannelSecurity security;
    std::atomic<bool> statusBad;      ///< the server certificate went BAD
    std::string statusReason;         ///< ... why (under the context mutex)
#if PARAS_SPVA_CLIENT
    paras::spva::TlsSocket* tlsSocket;
    std::shared_ptr<paras::spva::CertStatusMonitor::Watch> statusWatch;
#endif

    /**
     * @brief A circuit to `a`, port `p`, over TLS when `t` (connected by
     *        start()).
     */
    PVACircuit(const std::shared_ptr<Impl>& c, const std::string& a, uint16_t p, bool t)
        : ctx(c), address(a), port(p), tls(t), key((t ? "tls/" : "") + a + ":" + std::to_string(p)),
          plain(osal::createTcpSocket()), socket(plain), sendMutex(osal::createMutex()),
          task(0), stopping(false), ready(false), lastReceive(now()), echoSent(false), probe(), probeCount(0), answered(), answeredAt(-1e9),
          bigEndian(false),
          cache(), segments(), segmentCommand(0), security(), statusBad(false), statusReason()
#if PARAS_SPVA_CLIENT
          , tlsSocket(0), statusWatch()
#endif
    {
#if PARAS_SPVA_CLIENT
        /* The TLS socket owns the TCP socket; the handshake runs on the
         * circuit task once the TCP connection is up. */
        if(tls && plain != 0 && c->tls)
        {
            tlsSocket = c->tls->wrap(plain);
            if(tlsSocket != 0)
                socket = tlsSocket;
        }
#endif
    }

    /** @brief Closes the socket and joins the task. */
    ~PVACircuit()
    {
        delete task;
#if PARAS_SPVA_CLIENT
        statusWatch.reset();
#endif
        if(socket != 0)
            socket->close();
        delete socket;        // a TLS socket deletes the TCP socket too
        delete sendMutex;
    }

    /**
     * @brief Send one message: an 8-byte header (little-endian) and `payload`.
     *
     * @return false when the connection failed
     */
    bool send(uint8_t command, const std::vector<uint8_t>& payload)
    {
        uint8_t head[8] = { 0xCA, 2, 0x00, command, 0, 0, 0, 0 };
        const uint32_t n = static_cast<uint32_t>(payload.size());
        for(int i = 0; i < 4; ++i)
            head[4 + i] = static_cast<uint8_t>(n >> (8 * i));
        osal::LockGuard lock(*sendMutex);
        if(socket == 0 || socket->send(head, 8) != 8)
            return false;
        std::size_t sent = 0;
        while(sent < payload.size())
        {
            const int k = socket->send(&payload[sent], payload.size() - sent);
            if(k <= 0)
                return false;
            sent += static_cast<std::size_t>(k);
        }
        return true;
    }

    /**
     * @brief Receive exactly `len` bytes; `idleAllowed` lets a quiet connection
     *        wait (echoes keep it alive).
     *
     * @return false when the connection closed or failed
     */
    bool receiveAll(uint8_t* buf, std::size_t len, bool idleAllowed)
    {
        std::size_t got = 0;
        while(got < len)
        {
            if(stopping.load())
            {
                errno = ECONNRESET;
                return false;
            }
            const int n = socket->receive(buf + got, len - got);
            if(n > 0)
            {
                got += static_cast<std::size_t>(n);
                lastReceive = now();
                continue;
            }
            if(n == 0)
            {
                errno = ECONNRESET;
                return false;
            }
            if(errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
                return false;
            if(got == 0 && idleAllowed)
                return false;
        }
        return true;
    }

    void run();
    /**
     * @brief Secure PVA: handshake and server certificate status; false
     *        (circuit already reported down) when the server cannot be used.
     */
    bool startTls(const std::shared_ptr<Impl>& c);
    bool clientCertificate(const std::shared_ptr<Impl>& c) const;
};

/**
 * @brief A pvAccess channel: searched over UDP, then created on its server's
 *        circuit; reconnects by itself.
 */
struct PVAChannel : Channel, std::enable_shared_from_this<PVAChannel>
{
    /** @brief Where the channel is in its life. */
    enum State { SEARCHING, CONNECTING, CONNECTED, CLOSED };
    /**
     * @brief One monitor: its callback, the queue size asked for, its id on the
     *        current circuit and the complete value kept up to date.
     */
    struct Sub
    {
        MonitorCallback callback;
        unsigned queueSize = 0; ///< record[queueSize] asked of the server (0: default)
        uint32_t ioid;          ///< 0: not established on the current circuit
        std::shared_ptr<WireField> type;
        PVValue::Node cache;    ///< the complete value, updated by each message
    };

    std::weak_ptr<Impl> ctx;
    std::string name_;
    uint32_t cid;
    /** @brief Guarded by the context mutex. */
    State state;
    uint32_t sid;
    std::shared_ptr<PVACircuit> circuit;
    double nextSearch;
    double searchInterval;
    std::shared_ptr<WireField> type;     ///< of the whole structure, from the connect GET
    Data meta;                           ///< the connect GET: display, enum choices
    std::vector<ConnectionCallback> connectionCallbacks;
    std::map<uint32_t, Sub> subs;

    /** @brief A channel `n` with client id `id`. */
    PVAChannel(const std::shared_ptr<Impl>& c, const std::string& n, uint32_t id)
        : ctx(c), name_(n), cid(id), state(SEARCHING), sid(0), circuit(), nextSearch(0),
          searchInterval(0.03), type(), meta(), connectionCallbacks(), subs()
    {
    }

    /** @brief The PV name. */
    const std::string& name() const override { return name_; }
    bool connected() const override;
    std::size_t elementCount() const override;
    std::string nativeType() const override;
    /** @brief Always true: pvAccess reports refused writes per put. */
    bool writable() const override { return true; }
    Display display() const override;
    void onConnection(const ConnectionCallback& callback) override;
    void get(const GetCallback& callback) override;
    bool put(const Value& value, const PutCallback& callback) override;
    bool putFields(const std::vector<std::pair<std::string, Value> >& fields, const PutCallback& callback) override;
    std::shared_ptr<Subscription> monitor(unsigned mask, const MonitorCallback& callback) override;
    std::shared_ptr<Subscription> monitor(unsigned mask, const MonitorCallback& callback,
                                          const MonitorOptions& options) override;
    void close() override;
    std::string protocol() const override { return "pva"; }
    ChannelSecurity security() const override;
    void rpc(const Structure& arguments, const RpcCallback& callback) override;
};

/**
 * @brief A pvAccess monitor handle; cancel() destroys the request on the
 *        server.
 */
struct PVASubscription : Subscription
{
    std::weak_ptr<Impl> ctx;
    std::weak_ptr<PVAChannel> channel;
    uint32_t subid;
    /** @brief A monitor of channel `ch` with subscription id `id`. */
    PVASubscription(const std::shared_ptr<Impl>& c, const std::shared_ptr<PVAChannel>& ch, uint32_t id)
        : ctx(c), channel(ch), subid(id) {}
    /** @brief Cancels the monitor. */
    ~PVASubscription() { cancel(); }
    /**
     * @brief Stop the monitor: forget the callback and destroy the request on
     *        the server.
     */
    void cancel() override
    {
        std::shared_ptr<Impl> c = ctx.lock();
        std::shared_ptr<PVAChannel> ch = channel.lock();
        if(!c || !ch)
            return;
        osal::LockGuard lock(*c->mutex);
        std::map<uint32_t, PVAChannel::Sub>::iterator it = ch->subs.find(subid);
        if(it == ch->subs.end())
            return;
        const uint32_t ioid = it->second.ioid;
        ch->subs.erase(it);
        if(ioid != 0)
        {
            c->requests.erase(ioid);
            if(ch->state == PVAChannel::CONNECTED && ch->circuit)
            {
                Out o;
                o.u32(ch->sid);
                o.u32(ioid);
                ch->circuit->send(CMD_DESTROY_REQUEST, o.b);
            }
        }
    }
};

/**
 * @brief The server's address from a search response.
 *
 * An unspecified address (all zero, or the IPv4-mapped 0.0.0.0 of a server
 * listening on all interfaces) means: the address the response came from.
 */
std::string mappedAddress(const uint8_t a[16], const char* from)
{
    bool zero = true;
    for(int i = 0; i < 16; ++i)
        if(a[i] != 0 && !(i == 10 || i == 11))
            zero = false;
    if(zero)
        return from;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%u.%u.%u.%u", a[12], a[13], a[14], a[15]);
    return buf;
}

} // namespace

// ===========================================================================
// Channel
// ===========================================================================

namespace {

ChannelSecurity PVAChannel::security() const
{
    std::shared_ptr<Impl> c = ctx.lock();
    if(!c) return ChannelSecurity();
    osal::LockGuard lock(*c->mutex);
    if(state != CONNECTED || !circuit) return ChannelSecurity();
    return circuit->security;
}

/** @brief True while connected. */
bool PVAChannel::connected() const
{
    std::shared_ptr<Impl> c = ctx.lock();
    if(!c) return false;
    osal::LockGuard lock(*c->mutex);
    return state == CONNECTED;
}

std::size_t PVAChannel::elementCount() const
{
    std::shared_ptr<Impl> c = ctx.lock();
    if(!c) return 0;
    osal::LockGuard lock(*c->mutex);
    if(state != CONNECTED) return 0;
    return meta.value.empty() ? 1 : std::max<std::size_t>(1, meta.value.kind() == Value::ENUM ? 1 : meta.value.size());
}

/**
 * @brief The type of the value field, when connected ("double",
 *        "epics:nt/NTEnum:1.0" ...).
 */
std::string PVAChannel::nativeType() const
{
    std::shared_ptr<Impl> c = ctx.lock();
    if(!c) return std::string();
    osal::LockGuard lock(*c->mutex);
    if(state != CONNECTED || !type) return std::string();
    const WireField* v = member(*type, "value");
    if(v == 0)
        return type->id;
    if(v->code == 0x80 && v->id == "enum_t")
        return "enum_t";
    return fieldTypeName(*v);
}

Display PVAChannel::display() const
{
    std::shared_ptr<Impl> c = ctx.lock();
    if(!c) return Display();
    osal::LockGuard lock(*c->mutex);
    return meta.display;
}

void PVAChannel::onConnection(const ConnectionCallback& callback)
{
    std::shared_ptr<Impl> c = ctx.lock();
    if(!c) return;
    bool now = false;
    {
        osal::LockGuard lock(*c->mutex);
        connectionCallbacks.push_back(callback);
        now = state == CONNECTED;
    }
    if(now)
        callback(true);
}

/**
 * @brief Start a GET; the callback gets the value or the server's error.
 *
 * On a channel that is not connected it is called at once with an error.
 */
void PVAChannel::get(const GetCallback& callback)
{
    std::shared_ptr<Impl> c = ctx.lock();
    {
        if(c)
        {
            osal::LockGuard lock(*c->mutex);
            if(state == CONNECTED)
            {
                Impl::Request r;
                r.kind = Impl::Request::GET;
                r.cid = cid;
                r.get = callback;
                c->startRequest(*this, c->newIoid(), r);
                return;
            }
        }
    }
    callback(Status::error(-1, "channel not connected"), Data());
}

/** @brief PUT of the "value" field. */
bool PVAChannel::put(const Value& value, const PutCallback& callback)
{
    std::shared_ptr<Impl> c = ctx.lock();
    if(!c) return false;
    osal::LockGuard lock(*c->mutex);
    if(state != CONNECTED)
        return false;
    Impl::Request r;
    r.kind = Impl::Request::PUT;
    r.cid = cid;
    r.put = callback;
    r.putValue = value;
    c->startRequest(*this, c->newIoid(), r);
    return true;
}

/** @brief PUT of several named fields in one request. */
bool PVAChannel::putFields(const std::vector<std::pair<std::string, Value> >& fields, const PutCallback& callback)
{
    std::shared_ptr<Impl> c = ctx.lock();
    if(!c || fields.empty()) return false;
    osal::LockGuard lock(*c->mutex);
    if(state != CONNECTED)
        return false;
    Impl::Request r;
    r.kind = Impl::Request::PUT;
    r.cid = cid;
    r.put = callback;
    r.putFields = fields;
    c->startRequest(*this, c->newIoid(), r);
    return true;
}

std::shared_ptr<Subscription> PVAChannel::monitor(unsigned mask, const MonitorCallback& callback)
{
    return monitor(mask, callback, MonitorOptions());
}

/**
 * @brief A subscription with the requested queue size.
 *
 * It lives as long as the returned Subscription; if the channel reconnects, it
 * is started again.
 */
std::shared_ptr<Subscription> PVAChannel::monitor(unsigned, const MonitorCallback& callback,
                                                  const MonitorOptions& options)
{
    std::shared_ptr<Impl> c = ctx.lock();
    if(!c) return std::shared_ptr<Subscription>();
    uint32_t subid = 0;
    {
        osal::LockGuard lock(*c->mutex);
        subid = c->nextSubid++;
        Sub s;
        s.callback = callback;
        s.queueSize = options.queueSize;
        s.ioid = 0;
        subs[subid] = s;
        if(state == CONNECTED)
        {
            Impl::Request r;
            r.kind = Impl::Request::MONITOR;
            r.cid = cid;
            r.subid = subid;
            r.queueSize = options.queueSize;
            const uint32_t ioid = c->newIoid();
            subs[subid].ioid = ioid;
            c->startRequest(*this, ioid, r);
        }
    }
    return std::shared_ptr<Subscription>(new PVASubscription(c, shared_from_this(), subid));
}

/**
 * @brief RPC with the given arguments (pvcall); an error at once if not
 *        connected.
 */
void PVAChannel::rpc(const Structure& arguments, const RpcCallback& callback)
{
    std::shared_ptr<Impl> c = ctx.lock();
    if(c)
    {
        osal::LockGuard lock(*c->mutex);
        if(state == CONNECTED)
        {
            Impl::Request r;
            r.kind = Impl::Request::RPC;
            r.cid = cid;
            r.rpc = callback;
            r.rpcArguments = arguments.empty() ? Structure::create() : arguments;
            c->startRequest(*this, c->newIoid(), r);
            return;
        }
    }
    callback(Status::error(-1, "channel not connected"), Structure());
}

/**
 * @brief Close the channel: DESTROY_CHANNEL to the server if connected, and
 *        drop its requests.
 *
 * The object is released after the lock, never under it.
 */
void PVAChannel::close()
{
    std::shared_ptr<Impl> c = ctx.lock();
    if(!c) return;
    std::shared_ptr<PVAChannel> self;
    {
        osal::LockGuard lock(*c->mutex);
        if(state == CONNECTED && circuit)
        {
            Out o;
            o.u32(sid);
            o.u32(cid);
            circuit->send(CMD_DESTROY_CHANNEL, o.b);
        }
        state = CLOSED;
        subs.clear();
        connectionCallbacks.clear();
        for(std::map<uint32_t, Impl::Request>::iterator it = c->requests.begin(); it != c->requests.end();)
            if(it->second.cid == cid)
                c->requests.erase(it++);
            else
                ++it;
        std::map<uint32_t, std::shared_ptr<PVAChannel> >::iterator it = c->channels.find(cid);
        if(it != c->channels.end())
        {
            self = it->second;   // released after the lock
            c->channels.erase(it);
        }
    }
}

} // namespace

// ===========================================================================
// Context::PVAImpl
// ===========================================================================

/**
 * @brief Opens the UDP socket and reads the address list and TLS settings from
 *        `c`.
 */
Context::PVAImpl::PVAImpl(const Config& c)
    : config(c), mutex(osal::createMutex()), udp(osal::createUdpSocket()), udpPort(0), searchTask(0),
      running(false), nextCid(1), nextIoid(1), nextSubid(1), searchSequence(1)
{
    for(std::size_t i = 0; i < config.pvaAddressList.size(); ++i)
    {
        const std::string& entry = config.pvaAddressList[i];
        const std::string::size_type colon = entry.find(':');
        uint16_t port = config.pvaBroadcastPort;
        std::string host = entry;
        if(colon != std::string::npos)
        {
            host = entry.substr(0, colon);
            const long p = std::strtol(entry.c_str() + colon + 1, 0, 10);
            if(p > 0 && p < 65536)
                port = static_cast<uint16_t>(p);
        }
        searchTargets.push_back(std::make_pair(host, port));
    }
    if(config.pvaAutoAddressList)
        searchTargets.push_back(std::make_pair(std::string("255.255.255.255"), config.pvaBroadcastPort));

    tlsActive = false;
    if(config.pvaTlsKeychain.empty())
    {
        tlsState = "off (no EPICS_PVA_TLS_KEYCHAIN)";
        if(config.pvaTlsOnly)
            std::fprintf(stderr, "paras client: Secure PVA off (no EPICS_PVA_TLS_KEYCHAIN); "
                                 "TLS only is set: pvAccess channels will not connect\n");
    }
    else
    {
#if PARAS_SPVA_CLIENT
        std::string error;
        tls.reset(paras::spva::TlsClientContext::create(config.pvaTlsKeychain, config.pvaTlsPasswordFile, error));
        if(tls)
        {
            tlsActive = true;
            tlsState = tls->hasCertificate() ? "on as " + tls->identity() + " (x509)"
                                             : std::string("on, no client certificate (server-authenticated TLS)");
        }
        else
            tlsState = "unusable: " + error;
#else
        tlsState = "unusable: this PARAS build has no Secure PVA client (needs PARAS_PROTO_SPVA=y with OpenSSL, Linux)";
#endif
        if(!tlsActive)
            std::fprintf(stderr, "paras client: Secure PVA %s; %s\n", tlsState.c_str(),
                         config.pvaTlsOnly ? "TLS only is set: pvAccess channels will not connect"
                                           : "using plain pvAccess");
    }
}

/**
 * @brief Print `text` on stderr, once per `key` until the text changes (empty
 *        text: the problem is gone).
 */
void Context::PVAImpl::warn(const std::string& key, const std::string& text)
{
    {
        osal::LockGuard lock(*mutex);
        std::string& last = warned[key];
        if(last == text)
            return;
        last = text;
    }
    if(text.empty())
        return;                  // working again: the next problem is told
    std::fprintf(stderr, "paras client: %s\n", text.c_str());
}

/** @brief Stops the tasks and closes every circuit. */
Context::PVAImpl::~PVAImpl()
{
    stop();
#if PARAS_SPVA_CLIENT
    statusMonitor.reset();      // after every circuit has let go of its watch
#endif
    delete searchTask;
    if(udp != 0)
        udp->close();
    delete udp;
    delete mutex;
}

/** @brief Open the UDP socket for searches and start the search task. */
void Context::PVAImpl::start()
{
    if(udp == 0)
        return;
    /* A known port, so that the search response port can be named (EPICS
     * servers answer there; PARAS also answers the sender's port). */
    std::mt19937 rng(static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count()));
    for(int attempt = 0; attempt < 64 && udpPort == 0; ++attempt)
    {
        const uint16_t p = static_cast<uint16_t>(49152 + rng() % 16000);
        if(udp->bind(p))
            udpPort = p;
    }
    if(udpPort == 0)
        return;
    udp->setBroadcastEnabled(true);
    running.store(true);
    std::weak_ptr<PVAImpl> weak = shared_from_this();
    searchTask = osal::createTask([weak]()
    {
        if(std::shared_ptr<PVAImpl> self = weak.lock())
            self->searchLoop();
    }, "PARASpvaSearch", 0);
    if(searchTask == 0 || !searchTask->start())
        running.store(false);
}

/**
 * @brief Stop the search task, then every circuit's task (sockets shut down
 *        first, so no task stays blocked in a receive).
 */
void Context::PVAImpl::stop()
{
    if(!running.exchange(false))
        return;
    if(searchTask != 0)
        searchTask->join();
    std::vector<std::shared_ptr<PVACircuit> > all;
    {
        osal::LockGuard lock(*mutex);
        for(std::map<std::string, std::shared_ptr<PVACircuit> >::iterator it = circuits.begin(); it != circuits.end(); ++it)
            all.push_back(it->second);
        all.insert(all.end(), deadCircuits.begin(), deadCircuits.end());
        circuits.clear();
        deadCircuits.clear();
        channels.clear();
        requests.clear();
    }
    for(std::size_t i = 0; i < all.size(); ++i)
    {
        all[i]->stopping.store(true);
        if(all[i]->socket != 0)
            all[i]->socket->shutdown();
        if(all[i]->task != 0)
            all[i]->task->join();
#if PARAS_SPVA_CLIENT
        all[i]->statusWatch.reset();
#endif
    }
}

/**
 * @brief The search task: receive search responses, and send the searches that
 *        are due.
 *
 * Each unanswered search doubles the channel's interval, up to
 * EPICS_CA_MAX_SEARCH_PERIOD, as EPICS clients do. Circuits that died are
 * joined here, outside the lock.
 */
void Context::PVAImpl::searchLoop()
{
    std::vector<uint8_t> buf(65536);
    char from[64];
    while(running.load())
    {
        uint16_t fromPort = 0;
        const int n = udp->receiveFrom(&buf[0], buf.size(), from, sizeof from, fromPort);
        if(n > 0)
            onDatagram(&buf[0], n, from);

        std::vector<std::shared_ptr<PVAChannel> > due;
        std::vector<std::shared_ptr<PVACircuit> > reap;
        {
            osal::LockGuard lock(*mutex);
            const double t = now();
            for(std::map<uint32_t, std::shared_ptr<PVAChannel> >::iterator it = channels.begin(); it != channels.end(); ++it)
            {
                PVAChannel& ch = *it->second;
                if(ch.state != PVAChannel::SEARCHING || ch.nextSearch > t)
                    continue;
                due.push_back(it->second);
                ch.nextSearch = t + ch.searchInterval;
                ch.searchInterval = std::min(ch.searchInterval * 2, config.caMaxSearchPeriod);
            }
            reap.swap(deadCircuits);
        }
        if(!due.empty())
            sendSearches(due);
        for(std::size_t i = 0; i < reap.size(); ++i)
            if(reap[i]->task != 0)
                reap[i]->task->join();
    }
}

/**
 * @brief Send the due names, as many per datagram as fit, to every target:
 *        EPICS_PVA_ADDR_LIST entries and, with EPICS_PVA_AUTO_ADDR_LIST, the
 *        broadcast address (flag bit 7 marks a unicast search).
 */
void Context::PVAImpl::sendSearches(const std::vector<std::shared_ptr<PVAChannel> >& due)
{
    std::size_t next = 0;
    std::vector<uint8_t> buffer(65536 + 64);
    while(next < due.size())
    {
        for(std::size_t t = 0; t < searchTargets.size(); ++t)
        {
            const std::string& host = searchTargets[t].first;
            const bool broadcast = host == "255.255.255.255" ||
                                   (host.size() > 4 && host.compare(host.size() - 4, 4, ".255") == 0);
            PVASearchRequest req;
            {
                osal::LockGuard lock(*mutex);
                req.searchSequenceID = searchSequence++;
            }
            req.flags = broadcast ? 0x00 : 0x80;   // bit 7: sent as unicast
            std::memset(req.responseAddress, 0, sizeof req.responseAddress);
            req.responsePort = udpPort;
            if(tlsActive || config.pvaTlsOnly)
                req.addProtocol("tls");
            if(!config.pvaTlsOnly)
                req.addProtocol("tcp");
            std::size_t k = next;
            std::size_t bytes = 0;
            while(k < due.size() && bytes < 1200)
            {
                req.addChannel(static_cast<int32_t>(due[k]->cid), due[k]->name_);
                bytes += due[k]->name_.size() + 6;
                ++k;
            }
            BufferWriter out(&buffer[0], buffer.size());
            if(req.serialize(out))
                udp->sendTo(&buffer[0], out.position(), host.c_str(), searchTargets[t].second);
            if(t + 1 == searchTargets.size())
                next = k;
        }
        if(searchTargets.empty())
            break;
    }
}

/**
 * @brief A search response: each named channel that is still searching gets the
 *        server's address and a circuit (TLS when the server offers "tls" and
 *        this client has TLS; TCP otherwise, unless the client is TLS-only).
 */
void Context::PVAImpl::onDatagram(const uint8_t* data, int len, const char* from)
{
    if(len < 8 || data[0] != 0xCA || data[3] != CMD_SEARCH_RESPONSE)
        return;
    BufferReader in(data, static_cast<std::size_t>(len));
    PVASearchResponse r;
    if(!r.deserialize(in) || !r.found)
        return;
    const bool tlsReply = r.protocol == "tls";
    if(tlsReply ? !tlsActive : ((!r.protocol.empty() && r.protocol != "tcp") || config.pvaTlsOnly))
        return;
    const std::string address = mappedAddress(r.serverAddress, from);
    const uint16_t port = r.serverPort != 0 ? r.serverPort : config.pvaServerPort;
    osal::LockGuard lock(*mutex);
    for(std::size_t i = 0; i < r.searchInstanceIDs.size(); ++i)
    {
        std::map<uint32_t, std::shared_ptr<PVAChannel> >::iterator it =
            channels.find(static_cast<uint32_t>(r.searchInstanceIDs[i]));
        if(it == channels.end() || it->second->state != PVAChannel::SEARCHING)
            continue;
        PVAChannel& ch = *it->second;
        ch.state = PVAChannel::CONNECTING;
        ch.circuit = circuitFor(address, port, tlsReply);
        if(ch.circuit && ch.circuit->ready.load())
            sendCreate(ch);
    }
}

/**
 * @brief One circuit (TCP connection) per server address and protocol, shared
 *        by all its channels, as in EPICS.
 */
std::shared_ptr<PVACircuit> Context::PVAImpl::circuitFor(const std::string& address, uint16_t port, bool tls)
{
    const std::string key = (tls ? "tls/" : "") + address + ":" + std::to_string(port);
    std::map<std::string, std::shared_ptr<PVACircuit> >::iterator it = circuits.find(key);
    if(it != circuits.end())
        return it->second;
    std::shared_ptr<PVACircuit> c(new PVACircuit(shared_from_this(), address, port, tls));
    std::weak_ptr<PVACircuit> weak = c;
    c->task = osal::createTask([weak]()
    {
        if(std::shared_ptr<PVACircuit> self = weak.lock())
            self->run();
    }, "PARASpvaCircuit", 0);
    circuits[key] = c;
    if(c->task == 0 || !c->task->start())
    {
        circuits.erase(key);
        return std::shared_ptr<PVACircuit>();
    }
    return c;
}

/** @brief Send CREATE_CHANNEL for `ch` on its circuit. */
void Context::PVAImpl::sendCreate(PVAChannel& ch)
{
    Out o;
    o.u16(1);
    o.u32(ch.cid);
    o.str(ch.name_);
    ch.circuit->send(CMD_CREATE_CHANNEL, o.b);
}

/**
 * @brief Record the request and send its INIT (with the pvRequest: the fields
 *        and options; empty for RPC).
 */
void Context::PVAImpl::startRequest(PVAChannel& ch, uint32_t ioid, const Request& r)
{
    requests[ioid] = r;
    if(!ch.circuit)
        return;
    const uint8_t cmd = r.kind == Request::PUT ? CMD_PUT : r.kind == Request::MONITOR ? CMD_MONITOR
                      : r.kind == Request::RPC ? CMD_RPC : CMD_GET;
    Out o;
    o.u32(ch.sid);
    o.u32(ioid);
    o.u8(SUB_INIT);
    if(r.kind == Request::RPC)
    {
        o.u8(0x80); o.str(""); o.size(0);   // empty pvRequest
    }
    else if(r.kind == Request::MONITOR && r.queueSize > 0)
        writeQueuedRequest(o, r.queueSize);
    else
        writeWholeRequest(o);
    ch.circuit->send(cmd, o.b);
}

/**
 * @brief Send the MONITOR INIT of every monitor of `ch` (after it connected).
 */
void Context::PVAImpl::subscribeAll(PVAChannel& ch)
{
    for(std::map<uint32_t, PVAChannel::Sub>::iterator it = ch.subs.begin(); it != ch.subs.end(); ++it)
    {
        Request r;
        r.kind = Request::MONITOR;
        r.cid = ch.cid;
        r.subid = it->first;
        r.queueSize = it->second.queueSize;
        it->second.ioid = newIoid();
        it->second.cache = PVValue::Node();
        startRequest(ch, it->second.ioid, r);
    }
}

/**
 * @brief Fail every request of a channel.
 *
 * The callbacks are collected in calls and run after the lock is released, so
 * user code never runs under it.
 */
void Context::PVAImpl::failRequests(uint32_t cid, const std::string& why, std::vector<std::function<void()> >& calls)
{
    for(std::map<uint32_t, Request>::iterator it = requests.begin(); it != requests.end();)
    {
        if(it->second.cid != cid)
        {
            ++it;
            continue;
        }
        const Request r = it->second;
        requests.erase(it++);
        const Status st = Status::error(-1, why);
        if(r.kind == Request::GET && r.get)
            calls.push_back([r, st]() { r.get(st, Data()); });
        else if(r.kind == Request::PUT && r.put)
            calls.push_back([r, st]() { r.put(st); });
        else if(r.kind == Request::RPC && r.rpc)
            calls.push_back([r, st]() { r.rpc(st, Structure()); });
    }
}

/**
 * @brief A channel whose circuit went away searches again after delay; its user
 *        is told it disconnected.
 */
void Context::PVAImpl::backToSearching(PVAChannel& ch, std::vector<std::function<void()> >& calls, double delay)
{
    const bool wasConnected = ch.state == PVAChannel::CONNECTED;
    ch.state = PVAChannel::SEARCHING;
    ch.circuit.reset();
    ch.sid = 0;
    ch.searchInterval = 0.03;
    ch.nextSearch = now() + delay;
    for(std::map<uint32_t, PVAChannel::Sub>::iterator it = ch.subs.begin(); it != ch.subs.end(); ++it)
        it->second.ioid = 0;
    failRequests(ch.cid, "channel disconnected", calls);
    if(wasConnected)
        for(std::size_t i = 0; i < ch.connectionCallbacks.size(); ++i)
        {
            ConnectionCallback cb = ch.connectionCallbacks[i];
            calls.push_back([cb]() { cb(false); });
        }
}

/** @brief A circuit connected: create every channel waiting for it. */
void Context::PVAImpl::circuitReady(PVACircuit* circuit)
{
    osal::LockGuard lock(*mutex);
    for(std::map<uint32_t, std::shared_ptr<PVAChannel> >::iterator it = channels.begin(); it != channels.end(); ++it)
        if(it->second->state == PVAChannel::CONNECTING && it->second->circuit.get() == circuit)
            sendCreate(*it->second);
}

/** @brief A circuit closed: every channel on it goes back to searching. */
void Context::PVAImpl::circuitDown(PVACircuit* circuit, const std::string& reason)
{
    std::vector<std::function<void()> > calls;
    {
        osal::LockGuard lock(*mutex);
        std::map<std::string, std::shared_ptr<PVACircuit> >::iterator found = circuits.find(circuit->key);
        if(found != circuits.end() && found->second.get() == circuit)
        {
            deadCircuits.push_back(found->second);
            circuits.erase(found);
        }
        for(std::map<uint32_t, std::shared_ptr<PVAChannel> >::iterator it = channels.begin(); it != channels.end(); ++it)
            if(it->second->circuit.get() == circuit)
                backToSearching(*it->second, calls, 0.5);
    }
    PVA_CLIENT_DEBUG("connection %s down: %s", circuit->key.c_str(), reason.c_str());
    for(std::size_t i = 0; i < calls.size(); ++i)
        calls[i]();
}

/**
 * @brief One message from a server, by command: channel created or destroyed,
 *        the INIT and data replies of GET/PUT/MONITOR/RPC/GET_FIELD, and
 *        errors.
 *
 * As everywhere in this file, callbacks are collected and run after the lock.
 */
void Context::PVAImpl::onMessage(PVACircuit* circuit, uint8_t command, const std::vector<uint8_t>& payload)
{
    std::vector<std::function<void()> > calls;
    BufferReader in(payload.empty() ? 0 : &payload[0], payload.size());
    {
        osal::LockGuard lock(*mutex);
        switch(command)
        {
        case CMD_CREATE_CHANNEL:
        {
            uint32_t cid = 0, sid = 0;
            Status st;
            if(!pvawire::readLE32(in, cid) || !pvawire::readLE32(in, sid) || !readStatus(in, st))
                break;
            std::map<uint32_t, std::shared_ptr<PVAChannel> >::iterator it = channels.find(cid);
            if(it == channels.end() || it->second->state != PVAChannel::CONNECTING)
                break;
            PVAChannel& ch = *it->second;
            if(!st.ok)
            {
                backToSearching(ch, calls, 1.0);   // not on this server after all
                break;
            }
            ch.sid = sid;
            Request r;
            r.kind = Request::META;
            r.cid = cid;
            startRequest(ch, newIoid(), r);
            break;
        }
        case CMD_DESTROY_CHANNEL:
        {
            uint32_t sid = 0, cid = 0;
            if(!pvawire::readLE32(in, sid) || !pvawire::readLE32(in, cid))
                break;
            std::map<uint32_t, std::shared_ptr<PVAChannel> >::iterator it = channels.find(cid);
            if(it != channels.end() && it->second->circuit.get() == circuit)
                backToSearching(*it->second, calls, 0.5);
            break;
        }
        case CMD_GET:
        case CMD_PUT:
        case CMD_MONITOR:
        case CMD_RPC:
        {
            uint32_t ioid = 0;
            uint8_t sub = 0;
            if(!pvawire::readLE32(in, ioid) || !readByte(in, sub))
                break;
            std::map<uint32_t, Request>::iterator rit = requests.find(ioid);
            if(rit == requests.end())
                break;
            Request& r = rit->second;
            std::map<uint32_t, std::shared_ptr<PVAChannel> >::iterator cit = channels.find(r.cid);
            if(cit == channels.end())
            {
                requests.erase(rit);
                break;
            }
            PVAChannel& ch = *cit->second;
            Out destroy;
            destroy.u32(ch.sid);
            destroy.u32(ioid);

            /* --- INIT response: status and (except RPC) the type --- */
            if(sub & SUB_INIT)
            {
                Status st;
                if(!readStatus(in, st))
                    break;
                if(st.ok && r.kind != Request::RPC &&
                   (!pvawire::readFieldDesc(in, circuit->cache, r.type) || !r.type))
                    st = Status::error(-1, "could not decode the type");
                if(!st.ok)
                {
                    const Request done = r;
                    requests.erase(rit);
                    if(done.kind == Request::META)
                    {
                        /* The channel exists but has no value (an RPC
                         * service): connected, without type or metadata. */
                        ch.circuit->send(CMD_DESTROY_REQUEST, destroy.b);
                        ch.type.reset();
                        ch.meta = Data();
                        ch.state = PVAChannel::CONNECTED;
                        for(std::size_t i = 0; i < ch.connectionCallbacks.size(); ++i)
                        {
                            ConnectionCallback cb = ch.connectionCallbacks[i];
                            calls.push_back([cb]() { cb(true); });
                        }
                        break;
                    }
                    if(done.kind == Request::GET && done.get)
                        calls.push_back([done, st]() { done.get(st, Data()); });
                    else if(done.kind == Request::PUT && done.put)
                        calls.push_back([done, st]() { done.put(st); });
                    else if(done.kind == Request::RPC && done.rpc)
                        calls.push_back([done, st]() { done.rpc(st, Structure()); });
                    break;
                }
                r.initDone = true;
                Out o;
                o.u32(ch.sid);
                o.u32(ioid);
                if(r.kind == Request::MONITOR)
                {
                    std::map<uint32_t, PVAChannel::Sub>::iterator s = ch.subs.find(r.subid);
                    if(s == ch.subs.end())
                    {
                        requests.erase(rit);
                        break;
                    }
                    s->second.type = r.type;
                    o.u8(SUB_START);
                }
                else if(r.kind == Request::PUT && !r.putFields.empty())
                {
                    /* Several fields in one request: one changed-bit per
                     * field, the data in structure (offset) order. */
                    std::vector<std::pair<std::size_t, std::vector<uint8_t> > > parts;
                    std::string badPath;
                    for(std::size_t k = 0; k < r.putFields.size() && badPath.empty(); ++k)
                    {
                        std::vector<Step> steps;
                        std::size_t offset = 0;
                        const WireField* target = 0;
                        Out data;
                        splitPath(r.putFields[k].first, steps);
                        if(!fieldOffset(*r.type, steps, 0, 0, offset, target) ||
                           !encodeLeaf(data, target->code, r.putFields[k].second))
                            badPath = r.putFields[k].first;
                        else
                            parts.push_back(std::make_pair(offset, data.b));
                    }
                    std::sort(parts.begin(), parts.end(),
                              [](const std::pair<std::size_t, std::vector<uint8_t> >& a,
                                 const std::pair<std::size_t, std::vector<uint8_t> >& b) { return a.first < b.first; });
                    for(std::size_t k = 1; k < parts.size() && badPath.empty(); ++k)
                        if(parts[k].first == parts[k - 1].first)
                            badPath = "(the same field twice)";
                    if(!badPath.empty())
                    {
                        const Request done = r;
                        requests.erase(rit);
                        ch.circuit->send(CMD_DESTROY_REQUEST, destroy.b);
                        const Status bad = Status::error(-1, "no writable field " + badPath);
                        if(done.put)
                            calls.push_back([done, bad]() { done.put(bad); });
                        break;
                    }
                    o.u8(0x00);
                    std::vector<uint8_t> bits(parts.back().first / 8 + 1, 0);
                    for(std::size_t k = 0; k < parts.size(); ++k)
                        bits[parts[k].first / 8] |= static_cast<uint8_t>(1u << (parts[k].first % 8));
                    o.size(bits.size());
                    o.bytes(bits);
                    for(std::size_t k = 0; k < parts.size(); ++k)
                        o.bytes(parts[k].second);
                }
                else if(r.kind == Request::PUT)
                {
                    /* Which field: "value", or "value.index" for an enum. */
                    std::vector<Step> steps;
                    const WireField* v = member(*r.type, "value");
                    std::string path = "value";
                    Value put = r.putValue;
                    if(v && v->code == 0x80 && v->id == "enum_t")
                    {
                        path = "value.index";
                        if(put.kind() == Value::STRING)
                        {
                            const std::vector<std::string>& choices = ch.meta.display.enumStrings;
                            const std::string want = put.toString();
                            int index = -1;
                            for(std::size_t i = 0; i < choices.size(); ++i)
                                if(choices[i] == want)
                                    index = static_cast<int>(i);
                            if(index < 0)
                            {
                                char* end = 0;
                                const long n = std::strtol(want.c_str(), &end, 10);
                                if(end != want.c_str() && *end == '\0')
                                    index = static_cast<int>(n);
                            }
                            if(index < 0)
                            {
                                const Request done = r;
                                requests.erase(rit);
                                ch.circuit->send(CMD_DESTROY_REQUEST, destroy.b);
                                const Status bad = Status::error(-1, "not one of the choices: " + want);
                                if(done.put)
                                    calls.push_back([done, bad]() { done.put(bad); });
                                break;
                            }
                            put = Value(index);
                        }
                    }
                    std::size_t offset = 0;
                    const WireField* target = 0;
                    Out data;
                    splitPath(path, steps);
                    if(!fieldOffset(*r.type, steps, 0, 0, offset, target) || !encodeLeaf(data, target->code, put))
                    {
                        const Request done = r;
                        requests.erase(rit);
                        ch.circuit->send(CMD_DESTROY_REQUEST, destroy.b);
                        const Status bad = Status::error(-1, "this channel has no writable value field");
                        if(done.put)
                            calls.push_back([done, bad]() { done.put(bad); });
                        break;
                    }
                    o.u8(0x00);
                    std::vector<uint8_t> bits(offset / 8 + 1, 0);
                    bits[offset / 8] |= static_cast<uint8_t>(1u << (offset % 8));
                    o.size(bits.size());
                    o.bytes(bits);
                    o.bytes(data.b);
                }
                else if(r.kind == Request::RPC)
                {
                    o.u8(0x00);
                    const std::shared_ptr<const Structure::Impl> a = r.rpcArguments.impl();
                    if(!encodeDesc(o, *a->type) || !encodeData(o, *a->type, &a->node))
                    {
                        const Request done = r;
                        requests.erase(rit);
                        ch.circuit->send(CMD_DESTROY_REQUEST, destroy.b);
                        const Status bad = Status::error(-1, "could not encode the RPC arguments");
                        if(done.rpc)
                            calls.push_back([done, bad]() { done.rpc(bad, Structure()); });
                        break;
                    }
                }
                else
                    o.u8(0x00);   // GET / META
                const uint8_t cmd = command;
                ch.circuit->send(cmd, o.b);
                break;
            }

            /* --- MONITOR updates --- */
            if(r.kind == Request::MONITOR)
            {
                std::map<uint32_t, PVAChannel::Sub>::iterator s = ch.subs.find(r.subid);
                if(s == ch.subs.end() || !s->second.type)
                    break;
                if(sub & SUB_DESTROY)
                {
                    s->second.ioid = 0;   // ended by the server
                    requests.erase(rit);
                    break;
                }
                std::vector<uint8_t> changed, overrun;
                if(!readBits(in, changed) ||
                   !readPartial(in, *s->second.type, circuit->cache, changed, 0, s->second.cache))
                    break;
                Data d = makeData(s->second.type, s->second.cache);
                /* Overrun bits follow the value: earlier updates were merged. */
                if(in.remaining() > 0 && readBits(in, overrun))
                    for(std::size_t i = 0; i < overrun.size(); ++i)
                        if(overrun[i] != 0)
                            d.overrun = true;
                MonitorCallback cb = s->second.callback;
                calls.push_back([cb, d]() { cb(d); });
                break;
            }

            /* --- operation responses --- */
            Status st;
            if(!readStatus(in, st))
                break;
            const Request done = r;
            requests.erase(rit);
            ch.circuit->send(CMD_DESTROY_REQUEST, destroy.b);
            if(done.kind == Request::PUT)
            {
                if(done.put)
                    calls.push_back([done, st]() { done.put(st); });
                break;
            }
            if(done.kind == Request::RPC)
            {
                std::shared_ptr<Structure::Impl> result(new Structure::Impl());
                if(st.ok && (!pvawire::readFieldDesc(in, circuit->cache, result->type) ||
                             (result->type && !pvawire::readValue(in, *result->type, circuit->cache, result->node))))
                    st = Status::error(-1, "could not decode the RPC result");
                const Structure out = (st.ok && result->type) ? Structure(result) : Structure();
                if(done.rpc)
                    calls.push_back([done, st, out]() { done.rpc(st, out); });
                break;
            }
            /* GET or META: changed-bitset and the data. */
            PVValue::Node node;
            std::vector<uint8_t> changed;
            if(st.ok && (!readBits(in, changed) || !readPartial(in, *done.type, circuit->cache, changed, 0, node)))
                st = Status::error(-1, "could not decode the value");
            if(done.kind == Request::GET)
            {
                const Data d = st.ok ? makeData(done.type, node) : Data();
                if(done.get)
                    calls.push_back([done, st, d]() { done.get(st, d); });
                break;
            }
            if(!st.ok)
            {
                backToSearching(ch, calls, 2.0);
                break;
            }
            ch.type = done.type;
            ch.meta = makeData(done.type, node);
            ch.state = PVAChannel::CONNECTED;
            for(std::size_t i = 0; i < ch.connectionCallbacks.size(); ++i)
            {
                ConnectionCallback cb = ch.connectionCallbacks[i];
                calls.push_back([cb]() { cb(true); });
            }
            subscribeAll(ch);
            break;
        }
        default:
            break;   // ECHO replies, MESSAGE (server notices), ...
        }
    }
    for(std::size_t i = 0; i < calls.size(); ++i)
        calls[i]();
}

// ===========================================================================
// Circuit task
// ===========================================================================

namespace {

/** @brief True when this client presents a certificate on TLS connections. */
bool PVACircuit::clientCertificate(const std::shared_ptr<Impl>& c) const
{
#if PARAS_SPVA_CLIENT
    return c->tls && c->tls->hasCertificate();
#else
    (void)c;
    return false;
#endif
}

/**
 * @brief Secure PVA: TLS on the new connection, with this client's certificate
 *        if configured, and the server's certificate checked.
 */
bool PVACircuit::startTls(const std::shared_ptr<Impl>& c)
{
#if PARAS_SPVA_CLIENT
    namespace spva = paras::spva;
    const std::string where = address + ":" + std::to_string(port);
    if(tlsSocket == 0)
    {
        c->circuitDown(this, "TLS unavailable");
        return false;
    }
    std::string error;
    if(!tlsSocket->connectHandshake(5000, error))
    {
        if(!stopping.load())
            c->warn(key, "Secure PVA handshake with " + where + " failed: " + error);
        c->circuitDown(this, "TLS handshake failed: " + error);
        return false;
    }
    const spva::PeerCredentials& server = tlsSocket->credentials();
    {
        osal::LockGuard lock(*c->mutex);
        security.tls = true;
        security.server = server.subject;
        security.serverCertId = server.certId;
        security.serverStatus = "unchecked";
    }
    PVA_CLIENT_DEBUG("%s: TLS %s, server %s", where.c_str(), tlsSocket->sessionDescription().c_str(),
                     server.subject.c_str());

    /* The server certificate's status (spec 7.3.1, peer-cert gate): with a
     * status PV, wait for GOOD; give up on an authoritative other status or
     * when no status arrives in time. While the circuit runs, BAD closes it. */
    if(server.statusPv.empty() || c->config.pvaTlsNoRevocationCheck)
    {
        c->warn(key, std::string());
        return true;
    }
    std::weak_ptr<PVACircuit> weak = shared_from_this();
    std::weak_ptr<Impl> weakCtx = c;
    spva::CertStatusMonitor::Listener listener = [weak, weakCtx](const spva::StatusReport& report)
    {
        if(report.cls != spva::StatusClass::Bad)
            return;
        std::shared_ptr<PVACircuit> self = weak.lock();
        std::shared_ptr<Impl> ctx = weakCtx.lock();
        if(!self || !ctx)
            return;
        {
            osal::LockGuard lock(*ctx->mutex);
            self->statusReason = "server certificate " + report.describe();
        }
        self->statusBad.store(true);
        if(self->socket != 0)
            self->socket->shutdown();    // the circuit task sees the close
    };
    {
        osal::LockGuard lock(*c->mutex);
        if(!c->statusMonitor)
            c->statusMonitor.reset(new spva::CertStatusMonitor(c->tls->trustStore()));
    }
    statusWatch = c->statusMonitor->watch(server.statusPv, tlsSocket->peerCertificate(),
                                          tlsSocket->peerIssuer(), listener);
    if(!statusWatch)
    {
        c->warn(key, "Secure PVA to " + where + ": cannot watch the server certificate status " + server.statusPv);
        c->circuitDown(this, "certificate status unavailable");
        return false;
    }
    const double deadline = now() + c->config.pvaTlsStatusWait;
    for(;;)
    {
        if(stopping.load() || !c->running.load())
        {
            c->circuitDown(this, "stopped");
            return false;
        }
        const spva::StatusReport report = statusWatch->report();
        if(report.received && report.cls == spva::StatusClass::Good)
            break;
        std::string refusal;
        if(report.received && report.authoritative)
            refusal = "server certificate " + report.describe();
        else if(now() >= deadline)
            refusal = "no status for the server certificate from " + server.statusPv +
                      (report.received ? " (" + report.describe() + ")" : std::string(" (status service not reached)"));
        if(!refusal.empty())
        {
            c->warn(key, "Secure PVA to " + where + " refused: " + refusal);
            c->circuitDown(this, refusal);
            return false;
        }
        osal::sleepMilliseconds(50);
    }
    {
        osal::LockGuard lock(*c->mutex);
        security.serverStatus = "GOOD";
    }
    c->warn(key, std::string());
    return true;
#else
    c->circuitDown(this, "TLS unavailable");
    return false;
#endif
}

/**
 * @brief A circuit's task: connect, the handshake (byte order, validation, with
 *        the authentication method), then read messages until the connection
 *        closes.
 *
 * An echo probe is sent at 60 % of the connection timeout when the server has
 * been silent.
 */
void PVACircuit::run()
{
    std::shared_ptr<Impl> c = ctx.lock();
    if(!c)
        return;
    if(plain == 0 || !plain->connect(address.c_str(), port, 3000))
    {
        c->circuitDown(this, "connect failed");
        return;
    }
    if(tls && !startTls(c))
        return;
    socket->setReceiveTimeoutSeconds(1);

    std::vector<uint8_t> payload;
    std::string reason = "closed";
    while(!stopping.load() && c->running.load())
    {
        uint8_t head[8];
        if(!receiveAll(head, 8, true))
        {
            if(stopping.load())
                break;
            const double idle = now() - lastReceive;
            if(errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            {
                if(idle > c->config.connectionTimeout)
                {
                    reason = "no response";
                    break;
                }
                /* Probe well within the connection timeout: at 60 % of it (18 s by
                 * default, after a server's own 15 s probe, so they rarely cross),
                 * and at least 2 s before it, as silence is checked every second. */
                const double probeAfter = std::min(0.6 * c->config.connectionTimeout,
                                                   c->config.connectionTimeout - 2.0);
                if(idle > probeAfter && !echoSent && ready.load())
                {
                    echoSent = true;
                    const char* marker = "PARAScli";
                    probe.assign(marker, marker + 8);
                    ++probeCount;
                    for(int i = 0; i < 4; ++i)
                        probe.push_back(static_cast<uint8_t>(probeCount >> (8 * i)));
                    send(CMD_ECHO, probe);
                    PVA_CLIENT_DEBUG("%s:%u silent for %.0f s: probe sent", address.c_str(), port, idle);
                }
                continue;
            }
            break;
        }
        echoSent = false;
        if(head[0] != 0xCA)
        {
            reason = "not a pvAccess server";
            break;
        }
        const uint8_t flags = head[2];
        const uint8_t command = head[3];
        const bool big = (flags & 0x80) != 0;
        uint32_t size = 0;
        for(int i = 0; i < 4; ++i)
            size |= static_cast<uint32_t>(head[big ? 7 - i : 4 + i]) << (8 * i);
        if(flags & 0x01)
        {
            /* Control message, no payload; 2 = set byte order. */
            if(command == 2)
                bigEndian = big;
            continue;
        }
        if(big || bigEndian)
        {
            reason = "big-endian pvAccess servers are not supported";
            break;
        }
        if(size > 256u * 1024u * 1024u)
        {
            reason = "message too large";
            break;
        }
        payload.resize(size);
        if(size > 0 && !receiveAll(&payload[0], size, false))
            break;

        const uint8_t segment = flags & 0x30;
        if(segment != 0)
        {
            if(segment == 0x10)            // first
            {
                segments = payload;
                segmentCommand = command;
                continue;
            }
            segments.insert(segments.end(), payload.begin(), payload.end());
            if(segment == 0x30)            // middle
                continue;
            payload.swap(segments);        // last
            segments.clear();
        }

        if(command == CMD_ECHO)
        {
            if(!probe.empty() && payload == probe)
            {
                probe.clear();                 // the answer to our probe
                PVA_CLIENT_DEBUG("%s:%u answered our probe", address.c_str(), port);
            }
            else if(payload == answered && now() - answeredAt < 5.0)
            {
                /* Our answer bouncing back: the server took it for a probe. */
                PVA_CLIENT_DEBUG("%s:%u echoed our answer back: not answered again", address.c_str(), port);
            }
            else
            {
                PVA_CLIENT_DEBUG("%s:%u probed us (%zu bytes): answering", address.c_str(), port, payload.size());
                answered = payload;
                answeredAt = now();
                if(!send(CMD_ECHO, payload))   // the server's probe: same bytes back
                    break;
            }
            continue;
        }
        if(command == CMD_VALIDATION)
        {
            /* The server lists its methods (buffer size, registry size,
             * methods). "x509" when this TLS circuit presented a verified
             * certificate and the server offers it (SPVA spec 5.2, 6.1);
             * otherwise "anonymous". Neither has authentication data. */
            std::string method = "anonymous";
            if(tls && clientCertificate(c))
            {
                BufferReader in(payload.empty() ? 0 : &payload[0], payload.size());
                uint32_t bufferSize = 0;
                uint16_t registrySize = 0;
                int64_t count = 0;
                if(pvawire::readLE32(in, bufferSize) && pvawire::readLE16(in, registrySize) &&
                   pvawire::readSize(in, count))
                {
                    for(int64_t k = 0; k < count; ++k)
                    {
                        std::string offered;
                        if(!pvawire::readString(in, offered))
                            break;
                        if(offered == "x509")
                            method = "x509";
                    }
                }
            }
            {
                osal::LockGuard lock(*c->mutex);
                security.method = method;
            }
            Out o;
            o.u32(kReceiveBufferSize);
            o.u16(0x7FFF);
            o.u16(0);
            o.str(method);
            o.u8(0xFF);                    // no authentication data
            if(!send(CMD_VALIDATION, o.b))
                break;
            continue;
        }
        if(command == CMD_VALIDATED)
        {
            BufferReader in(payload.empty() ? 0 : &payload[0], payload.size());
            Status st;
            if(!readStatus(in, st) || !st.ok)
            {
                reason = "connection refused: " + st.message;
                break;
            }
            ready.store(true);
            c->circuitReady(this);
            continue;
        }
        c->onMessage(this, command, payload);
    }
    ready.store(false);
    if(statusBad.load())
    {
        osal::LockGuard lock(*c->mutex);
        reason = statusReason;
    }
    if(statusBad.load())
        c->warn(key, "closed Secure PVA connection to " + address + ":" + std::to_string(port) + ": " + reason);
    c->circuitDown(this, reason);
}

} // namespace

// ===========================================================================
// Entry points for Context
// ===========================================================================

namespace detail {

std::shared_ptr<Context::PVAImpl> pvaStart(const Config& config)
{
    std::shared_ptr<Context::PVAImpl> impl(new Context::PVAImpl(config));
    impl->start();
    return impl;
}

/** @brief A pvAccess channel `name` of context `impl`. */
std::shared_ptr<Channel> pvaChannel(const std::shared_ptr<Context::PVAImpl>& impl, const std::string& name)
{
    std::shared_ptr<PVAChannel> ch;
    {
        osal::LockGuard lock(*impl->mutex);
        ch.reset(new PVAChannel(impl, name, impl->nextCid++));
        ch->nextSearch = now() + ch->searchInterval;
        ch->searchInterval *= 2;
        impl->channels[ch->cid] = ch;
    }
    if(impl->running.load())
        impl->sendSearches(std::vector<std::shared_ptr<PVAChannel> >(1, ch));
    return ch;
}

/** @brief Stop the pvAccess side of a context. */
void pvaStop(const std::shared_ptr<Context::PVAImpl>& impl)
{
    if(impl)
        impl->stop();
}

/** @brief How this client uses TLS, for logs ("off" when no context). */
std::string pvaTlsDescription(const std::shared_ptr<Context::PVAImpl>& impl)
{
    return impl ? impl->tlsState : std::string("off");
}

} // namespace detail

} // namespace client
} // namespace paras
