/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ParasClient.h
 * @brief PARAS client core: Channel Access and pvAccess client for any C++
 *        application.
 *
 * No Qt, no EPICS base: built on the PARAS protocol codecs and the OSAL (Linux,
 * FreeRTOS, uC/OS-III, RTEMS).
 *
 *     paras::client::Context ctx;                       // EPICS_CA_* environment
 *     auto ch = ctx.channel("M1R1:LLRF:FPWR");
 *     ch->onConnection([](bool up) { ... });
 *     ch->get([](const Status& s, const Data& d) { d.value.toDouble(); d.display.units; });
 *     ch->put(Value(12.5), [](const Status& s) { ... });     // completes when processed
 *     auto sub = ch->monitor(kEventValue | kEventAlarm, [](const Data& d) { ... });
 *
 * Threads: the context runs a search task and one task per server circuit.
 * Callbacks run on those tasks and must not block; a GUI adapter (ParasQt, in
 * paras-apps)
 * queues them to its own thread. Monitor callbacks deliver every update the
 * server sends; a slow consumer should keep only the latest (Data is a
 * value type, cheap to copy).
 *
 * Secure PVA: with EPICS_PVA_TLS_KEYCHAIN set (a PKCS#12 keychain, as for
 * PVXS clients), pvAccess searches ask for "tls" too and the client
 * connects over TLS 1.3 to servers that offer it, presenting its
 * certificate ("x509" authentication); the server's certificate must chain
 * to the keychain's CA certificates. Channel::security() tells how a channel
 * is connected. Linux builds with PARAS_PROTO_SPVA=y (OpenSSL) only;
 * elsewhere the keychain is reported unusable and plain PVA is used.
 *
 * Names: "pva://NAME" or "ca://NAME" choose the protocol; a name without a
 * prefix uses Config::defaultProvider ("ca" unless set). CA names are "REC"
 * or "REC.FIELD"; PVA names are any channel name the server offers.
 *
 * pvAccess carries structures. Data::value, alarm, time and display are
 * filled from the normative-type fields (value, alarm, timeStamp, display,
 * control, valueAlarm); Data::structure holds the complete value of any
 * type (group PVs, NTTable, ...). Channel::rpc() calls pvAccess RPC services.
 */
#ifndef PARAS_CLIENT_H
#define PARAS_CLIENT_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace paras {
namespace client {

/** @brief A value: scalar or array of numbers, strings, or an enum state. */
class Value
{
public:
    /** @brief What the value holds. */
    enum Kind { EMPTY, NUMBER, STRING, ENUM };

    /** @brief An empty value. */
    Value() : kind_(EMPTY), numbers_(), strings_() {}
    /** @brief One number. */
    Value(double v) : kind_(NUMBER), numbers_(1, v), strings_() {}
    /** @brief One number (from an int). */
    Value(int v) : kind_(NUMBER), numbers_(1, v), strings_() {}
    /** @brief One string. */
    Value(const std::string& v) : kind_(STRING), numbers_(), strings_(1, v) {}
    /** @brief One string. */
    Value(const char* v) : kind_(STRING), numbers_(), strings_(1, v) {}
    /** @brief An array of numbers. */
    explicit Value(const std::vector<double>& v) : kind_(NUMBER), numbers_(v), strings_() {}
    /** @brief An array of strings. */
    explicit Value(const std::vector<std::string>& v) : kind_(STRING), numbers_(), strings_(v) {}
    static Value enumIndex(int index, const std::vector<std::string>& states = std::vector<std::string>())
    {
        Value v;
        v.kind_ = ENUM;
        v.numbers_.assign(1, index);
        v.strings_ = states;
        return v;
    }

    /** @brief What the value holds. */
    Kind kind() const { return kind_; }
    /** @brief True for an empty value (nothing was read). */
    bool empty() const { return kind_ == EMPTY; }
    /** @brief Number of elements. */
    std::size_t size() const { return kind_ == STRING ? strings_.size() : numbers_.size(); }

    /**
     * @brief First element as a number (enum: the state index; string: parsed,
     *        0 if not numeric).
     */
    double toDouble() const;
    /** @brief First element as text (enum: the state string; number: %g). */
    std::string toString() const;
    /** @brief All elements. */
    const std::vector<double>& numbers() const { return numbers_; }
    /** @brief All elements as strings (STRING and ENUM state names). */
    const std::vector<std::string>& strings() const { return strings_; }
    /**
     * @brief Enum: the state index and the state strings (from the channel's
     *        metadata).
     */
    int index() const { return numbers_.empty() ? -1 : static_cast<int>(numbers_[0]); }

private:
    friend class DataBuilder;
    Kind kind_;
    std::vector<double> numbers_;
    std::vector<std::string> strings_;
};

/** @brief The alarm of a reading: severity, EPICS status code and its name. */
struct Alarm
{
    int severity;          ///< 0 NO_ALARM, 1 MINOR, 2 MAJOR, 3 INVALID
    int status;            ///< EPICS alarm condition (HIHI = 3, LINK = 14, ...)
    std::string message;   ///< condition name ("HIHI", "LINK", "UDF", ...)
    /** @brief No alarm. */
    Alarm() : severity(0), status(0), message("NO_ALARM") {}
};

/** @brief The time stamp of a reading. */
struct TimeStamp
{
    int64_t secondsPastEpoch;   ///< POSIX epoch (1970-01-01 UTC)
    int32_t nanoseconds;
    /** @brief Time zero. */
    TimeStamp() : secondsPastEpoch(0), nanoseconds(0) {}
    /** @brief Seconds since the POSIX epoch, with the fraction. */
    double toDouble() const { return static_cast<double>(secondsPastEpoch) + nanoseconds * 1e-9; }
};

/**
 * @brief Display and control metadata, fetched once when the channel connects.
 */
struct Display
{
    std::string units;
    int precision;                       ///< -1: unknown
    double lowDisplay, highDisplay;
    double lowAlarm, lowWarning, highWarning, highAlarm;
    double lowControl, highControl;
    std::vector<std::string> enumStrings;
    std::string description;             ///< DESC (pvAccess display.description); empty over CA
    Display();
};

/**
 * @brief pvAccess: a complete structured value of any type (normative types,
 *        group PVs, NTTable, RPC arguments and results).
 *
 * Paths name nested fields: "value", "alarm.severity", "value.labels" (NTTable
 * columns are in "value"), "positions[2].x" (structure arrays). Copies share
 * data; set() copies first.
 */
class Structure
{
public:
    Structure();
    /**
     * @brief An empty structure to build, e.g. an RPC argument
     *        ("epics:nt/NTURI:1.0").
     */
    static Structure create(const std::string& typeId = std::string());

    bool empty() const;
    /**
     * @brief Type ID of the structure at `path` ("epics:nt/NTScalar:1.0",
     *        "enum_t", ...).
     */
    std::string typeId(const std::string& path = std::string()) const;
    /** @brief Member names of the structure at `path`, in order. */
    std::vector<std::string> fieldNames(const std::string& path = std::string()) const;
    bool has(const std::string& path) const;
    /**
     * @brief Type of the field at `path`: "double", "int32", "string[]",
     *        "structure", "structure[]", "union", "any", ...
     *
     * (empty if there is no such field).
     */
    std::string typeName(const std::string& path) const;
    /**
     * @brief A scalar or array field as a Value (an enum_t structure as ENUM).
     */
    Value value(const std::string& path) const;
    /** @brief Number of elements of a structure array. */
    std::size_t arraySize(const std::string& path) const;
    /**
     * @brief The whole value as JSON (objects, arrays, numbers, strings; NaN
     *        and infinities as null; 64-bit integers as numbers).
     */
    std::string toJson() const;

    /**
     * @brief Building: set a field, creating the structures on the way.
     *
     * Numbers are stored as double, text as string; arrays as arrays; ENUM as
     * enum_t.
     */
    Structure& set(const std::string& path, const Value& value);
    Structure& setTypeId(const std::string& path, const std::string& typeId);

    struct Impl;
    /** @brief The implementation (used by the protocol code). */
    std::shared_ptr<const Impl> impl() const { return impl_; }
    explicit Structure(const std::shared_ptr<Impl>& impl);
private:
    std::shared_ptr<Impl> impl_;
};

/**
 * @brief One reading: value, alarm, time stamp, and the channel's metadata.
 */
struct Data
{
    Value value;
    Alarm alarm;
    TimeStamp time;
    Display display;
    Structure structure;   ///< pvAccess: the complete value; empty for CA
    /**
     * @brief pvAccess monitors: the server merged earlier updates into this one
     *        (its queue for this monitor was full; see
     *        MonitorOptions::queueSize), so values were lost between the
     *        previous update and this one.
     */
    bool overrun = false;
};

/** @brief Options of a monitor. */
struct MonitorOptions
{
    /**
     * @brief pvAccess: updates the server may queue for this monitor before it
     *        merges them (pvRequest record[queueSize=N]); 0 = the server's
     *        default (PARAS: 1, the latest value).
     *
     * Ignored for CA.
     */
    unsigned queueSize = 0;
};

/**
 * @brief The result of an operation: ok, the protocol's code and a message.
 */
struct Status
{
    bool ok;
    int code;               ///< protocol status (CA: ECA code)
    std::string message;
    /** @brief Success. */
    Status() : ok(true), code(1), message("Normal successful completion") {}
    /** @brief A failure with `code` and `message`. */
    static Status error(int code, const std::string& message)
    {
        Status s;
        s.ok = false;
        s.code = code;
        s.message = message;
        return s;
    }
};

/** @brief Monitor event masks (EPICS DBE_*). */
const unsigned kEventValue    = 1;
const unsigned kEventLog      = 2;
const unsigned kEventAlarm    = 4;
const unsigned kEventProperty = 8;

typedef std::function<void(bool connected)> ConnectionCallback;
typedef std::function<void(const Status&, const Data&)> GetCallback;
typedef std::function<void(const Status&)> PutCallback;
typedef std::function<void(const Data&)> MonitorCallback;
typedef std::function<void(const Status&, const Structure&)> RpcCallback;

/**
 * @brief A monitor; cancel() (or destruction) stops it.
 *
 * Survives reconnects.
 */
class Subscription
{
public:
    /** @brief Deleting the subscription cancels it. */
    virtual ~Subscription() {}
    /** @brief Stop the monitor: no more callbacks after this returns. */
    virtual void cancel() = 0;
};

/** @brief How a channel is connected (pvAccess; CA is always plain). */
struct ChannelSecurity
{
    bool tls = false;             ///< TLS 1.3 (Secure PVA)
    std::string method;           ///< "x509", "ca" or "anonymous" (empty: not connected)
    std::string server;           ///< TLS: the server certificate's subject ("CN=bz10, O=TIFR")
    std::string serverCertId;     ///< TLS: \<issuer-skid>:\<serial>
    /**
     * @brief TLS: the server certificate's status: "GOOD" (checked with its
     *        status service), "unchecked" (it names none, or
     *        no_revocation_check).
     */
    std::string serverStatus;
};

/**
 * @brief A channel is one PV on some server.
 *
 * Everything is asynchronous: the calls return at once and the results arrive
 * in callbacks on the client's tasks. Callbacks must be quick and must not
 * block (no waiting for another PV inside a callback): hand the data to your
 * own task if work is needed.
 */
class Channel
{
public:
    /** @brief Deleting the channel closes it. */
    virtual ~Channel() {}

    /** @brief The PV name. */
    virtual const std::string& name() const = 0;
    /** @brief True while connected to a server. */
    virtual bool connected() const = 0;
    /**
     * @brief Native element count and type name ("DBF_DOUBLE", ...), when
     *        connected.
     */
    virtual std::size_t elementCount() const = 0;
    /** @brief The native type name ("DBF_DOUBLE", ...), when connected. */
    virtual std::string nativeType() const = 0;
    /**
     * @brief True when the server allows writes (CA access rights; always true
     *        for pvAccess).
     */
    virtual bool writable() const = 0;
    /** @brief Metadata as of the last connection. */
    virtual Display display() const = 0;

    /** @brief Called now (if connected) and on every connect / disconnect. */
    virtual void onConnection(const ConnectionCallback& callback) = 0;
    /** @brief One reading; fails at once (ok == false) when not connected. */
    virtual void get(const GetCallback& callback) = 0;
    /**
     * @brief Write; with a callback, completes when the server has processed it
     *        (CA WRITE_NOTIFY); without, fire and forget.
     *
     * False if not connected.
     */
    virtual bool put(const Value& value, const PutCallback& callback = PutCallback()) = 0;
    /**
     * @brief pvAccess: write several fields of the structure in ONE put
     *        request, e.g. both leaves of a group PV: {{"x", Value(1.5)}, {"y",
     *        Value(2.0)}}.
     *
     * Paths as in Structure ("a.b"); each must name a scalar or array field (an
     * enum_t: its ".index"). The server sees one request (a PARAS group PV
     * writes its members in +putorder). False if not connected or not PVA.
     */
    virtual bool putFields(const std::vector<std::pair<std::string, Value> >& fields,
                           const PutCallback& callback = PutCallback())
    {
        (void)fields; (void)callback;
        return false;
    }
    /**
     * @brief Updates for `mask` (kEvent*); established now or on connection,
     *        and again after every reconnect.
     */
    virtual std::shared_ptr<Subscription> monitor(unsigned mask, const MonitorCallback& callback) = 0;
    /**
     * @brief The same with options (queue size); protocols without them use the
     *        plain form.
     */
    virtual std::shared_ptr<Subscription> monitor(unsigned mask, const MonitorCallback& callback,
                                                  const MonitorOptions& options)
    {
        (void)options;
        return monitor(mask, callback);
    }
    /** @brief Stop: clears the channel on the server; no more callbacks. */
    virtual void close() = 0;

    /** @brief "ca" or "pva". */
    virtual std::string protocol() const { return "ca"; }
    /** @brief Transport and authentication of the current connection. */
    virtual ChannelSecurity security() const { return ChannelSecurity(); }
    /**
     * @brief pvAccess RPC: call the service with `arguments`; the callback gets
     *        the result.
     *
     * Fails at once (ok == false) when not connected or not PVA.
     */
    virtual void rpc(const Structure& arguments, const RpcCallback& callback)
    {
        callback(Status::error(-1, "RPC needs a pvAccess channel"), Structure());
    }
};

/**
 * @brief The client's settings: where to search (CA and pvAccess address lists
 *        and ports), timeouts and Secure PVA (client keychain).
 */
struct Config
{
    /**
     * @brief CA: where to send searches (EPICS_CA_ADDR_LIST, "host[:port]"),
     *        and whether to add the broadcast address
     *        (EPICS_CA_AUTO_ADDR_LIST).
     */
    std::vector<std::string> caAddressList;
    bool caAutoAddressList;
    uint16_t caServerPort;               ///< EPICS_CA_SERVER_PORT (5064)
    double caMaxSearchPeriod;            ///< seconds between searches, at most (EPICS_CA_MAX_SEARCH_PERIOD)
    double connectionTimeout;            ///< seconds of silence before a circuit is dead (EPICS_CA_CONN_TMO)
    std::string hostName;                ///< sent to the server (default: this host)
    std::string userName;                ///< sent to the server (default: USER)

    /**
     * @brief PVA: search addresses (EPICS_PVA_ADDR_LIST, "host[:port]"), the
     *        broadcast address (EPICS_PVA_AUTO_ADDR_LIST), the UDP search port
     *        (EPICS_PVA_BROADCAST_PORT, 5076) and the default TCP port
     *        (EPICS_PVA_SERVER_PORT, 5075).
     */
    std::vector<std::string> pvaAddressList;
    bool pvaAutoAddressList;
    uint16_t pvaBroadcastPort;
    uint16_t pvaServerPort;
    /**
     * @brief Protocol for names without "ca://" or "pva://"
     *        (PARAS_CLIENT_PROVIDER).
     */
    std::string defaultProvider;

    /**
     * @brief Secure PVA (the PVXS client variables):
     *   pvaTlsKeychain       EPICS_PVA_TLS_KEYCHAIN: PKCS#12 file with this
     *                        client's key and certificate and the CA
     *                        certificates (CA certificates alone: TLS
     *                        without a client certificate). Empty: no TLS.
     *   pvaTlsPasswordFile   EPICS_PVA_TLS_KEYCHAIN_PWD_FILE
     *   pvaTlsNoRevocationCheck  "no_revocation_check" in
     *                        EPICS_PVA_TLS_OPTIONS: a server certificate
     *                        naming a status PV is used without asking it
     *   pvaTlsOnly           PARAS_CLIENT_TLS_ONLY=YES: never fall back to
     *                        plain pvAccess (searches ask for "tls" only)
     *   pvaTlsStatusWait     seconds to wait for the first status of a
     *                        server certificate (PARAS_SPVA_ADMISSION_WAIT_MS)
     */
    std::string pvaTlsKeychain;
    std::string pvaTlsPasswordFile;
    bool pvaTlsNoRevocationCheck;
    bool pvaTlsOnly;
    double pvaTlsStatusWait;

    Config();
    /**
     * @brief Defaults overridden by the EPICS_CA_* and EPICS_PVA_* environment
     *        variables and PARAS_CLIENT_PROVIDER.
     */
    static Config fromEnvironment();
};

/**
 * @brief One Context per program normally: it holds the sockets, the search for
 *        PVs and the connections to servers, and is shared by all channels.
 */
class Context
{
public:
    explicit Context(const Config& config = Config::fromEnvironment());
    ~Context();
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;

    /**
     * @brief A channel; it starts searching at once.
     *
     * The context keeps it until Channel::close() or the context's destruction.
     */
    std::shared_ptr<Channel> channel(const std::string& name);

    /**
     * @brief Close every channel and stop the tasks (also done by the
     *        destructor).
     */
    void close();

    /**
     * @brief Secure PVA state, one line: "off (no EPICS_PVA_TLS_KEYCHAIN)", "on
     *        as CN=operator1, O=TIFR (x509)", "on, no client certificate", or
     *        "unusable: \<why>" (plain PVA is used then, unless TLS only).
     */
    std::string tlsDescription() const;

    struct Impl;
    struct PVAImpl;
private:
    std::shared_ptr<Impl> impl_;
    std::shared_ptr<PVAImpl> pva_;
};

} // namespace client
} // namespace paras

#endif
