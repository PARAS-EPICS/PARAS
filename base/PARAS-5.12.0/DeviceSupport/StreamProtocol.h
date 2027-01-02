/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_STREAM_PROTOCOL_H
#define PARAS_STREAM_PROTOCOL_H
/**
 * @file StreamProtocol.h
 * @brief StreamDevice protocol files (.proto), as EPICS StreamDevice 2.8 reads
 *        them, and the formats that turn record values into device text and
 *        back.
 *
 * No I/O here: DeviceSupport/StreamPort.* talks to the device and
 * DeviceSupport/DevStream.* runs the protocols for records.
 *
 * A protocol file holds settings, variables and protocols:
 *
 *     Terminator = CR LF;          # global settings, until overridden
 *     ReplyTimeout = 500;
 *     MAXI = 100;                  # a variable, used as $MAXI
 *     getCurrent { out "AD 8"; in "%d"; }
 *     setCurrent { out "WA %06d"; \@init { out "RA"; in "%d"; } }
 *     getStatus  { ReplyTimeout = 2000; out "S1"; in "%{OFF|ON}%*s"; }
 *
 * Commands: out, in, wait \<ms>, event(\<n>) \<ms> (as wait), exec (refused),
 * connect \<ms>, disconnect. Handlers: \@init, \@mismatch, \@replytimeout,
 * \@readtimeout, \@writetimeout. Settings: Terminator, InTerminator,
 * OutTerminator, ReplyTimeout, ReadTimeout, WriteTimeout, PollPeriod,
 * LockTimeout, ExtraInput (Error | Ignore), Separator, MaxInput.
 * Protocol arguments $1..$9 come from the link: "\@file.proto name(a,b) PORT".
 *
 * Formats: %[flags][width][.precision]conversion
 *   flags  - + space 0 # (printf), * (input: skip, do not store),
 *          ? (input: may be absent, default 0/empty)
 *   f e E g G   double           d i  signed integer (i: 0x.. hex, 0.. octal)
 *   u           unsigned          x X  hex          o  octal
 *   b           binary digits     c    characters   s  string
 *   r           raw bytes, big endian (width: byte count; '#': little endian)
 *   [set]       input: characters of a set ([A-Z0-9], [^\\r], ']' first is
 *               a member), e.g. %[^\\r] reads the rest of a reply with spaces
 *   {a|b|c}     enumeration: index 0, 1, 2 (a '=' value per choice: {off=0|on=5})
 *   \<sum>       checksum over the message so far: sum sum8 sum16 sum32 xor
 *               xor8 nsum notsum negsum crc8 ccitt16 crc16 modbus lrc hexlrc;
 *               binary by default, '0' flag: hexadecimal text
 */
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace paras {
namespace stream {

/**
 * @brief One % conversion of an out or in string: its flags, width, precision
 *        and conversion character.
 */
struct Format
{
    char conversion = 0;           ///< 'f', 'd', ..., '{' enum, '<' checksum
    bool left = false, plus = false, space = false, zero = false, alt = false;
    bool skip = false;             ///< '*'
    bool optional = false;         ///< '?'
    int width = -1;
    int precision = -1;
    std::vector<std::string> choices;   ///< %{...}
    std::vector<long> choiceValues;     ///< %{a=1|b=2}; index when no '='
    std::string checksum;               ///< %<...>
    std::string charset;                ///< %[...]: the characters (ranges expanded)
    bool charsetNegated = false;        ///< %[^...]

    bool isInteger() const;        ///< d i u x X o b c r and enum
    bool isDouble() const;         ///< f e E g G
    bool isString() const;         ///< s and [...]
};

/** @brief A piece of an out or in string: literal bytes or a format. */
struct Item
{
    bool isFormat = false;
    std::string text;              ///< literal bytes
    Format format;
};

/**
 * @brief The settings in force for a protocol: terminators, timeouts and the
 *        rest.
 */
struct Settings
{
    std::string inTerminator, outTerminator;
    bool inTerminatorSet = false, outTerminatorSet = false;
    int replyTimeoutMs = 1000;
    int readTimeoutMs = 100;
    int writeTimeoutMs = 100;
    int lockTimeoutMs = 5000;
    int pollPeriodMs = 100;
    bool extraInputError = true;
    std::string separator;
    int maxInput = 0;              ///< 0: up to the terminator
};

/**
 * @brief One command of a protocol: out, in, wait, event, connect or
 *        disconnect.
 */
struct Command
{
    /** @brief Which command. */
    enum Op { Out, In, Wait, Event, Connect, Disconnect };
    Op op = Out;
    std::vector<Item> items;       ///< out, in
    int milliseconds = 0;          ///< wait, event, connect
};

/** @brief A parsed protocol: its name, settings, commands and @-handlers. */
struct Protocol
{
    std::string name;
    Settings settings;
    std::vector<Command> body;
    std::vector<Command> onInit, onMismatch, onReplyTimeout, onReadTimeout, onWriteTimeout;
};

/**
 * @brief \@brief A parsed protocol file.
 *
 * Protocols are kept as text and built with their arguments when a record asks
 * for them, as StreamDevice does.
 */
class ProtocolFile
{
public:
    bool parse(const std::string& text, std::string& error);
    bool load(const std::string& path, std::string& error);
    /**
     * @brief \@brief Build `name` with arguments $1..$9; false with a message if
     *        unknown or malformed.
     */
    bool build(const std::string& name, const std::vector<std::string>& args, Protocol& out,
               std::string& error) const;
    std::vector<std::string> names() const;

private:
    /**
     * @brief A protocol as read from the file: its text, the global settings
     *        before it and its line.
     */
    struct Entry
    {
        std::string body;          // between the braces
        std::string settings;      // global assignments before the protocol
        int line = 0;
    };
    std::map<std::string, Entry> protocols_;
    std::map<std::string, std::string> variables_;
};

/**
 * @brief \@brief Find a protocol file: an absolute or relative path that exists, else
 *        in STREAM_PROTOCOL_PATH (':' separated), as StreamDevice.
 */
std::string findProtocolFile(const std::string& name);

/** @brief \@brief A value moving between a record and a format. */
struct Value
{
    double number = 0.0;
    long long integer = 0;
    std::string text;
    bool isText = false;           ///< stringin/stringout, or an enum's choice
};

/**
 * @brief \@brief Text for `format` and `value` (output).
 *
 * Checksums are handled by the message builder, not here. False if the value
 * does not fit the format (e.g. an enum index without a choice).
 */
bool formatValue(const Format& format, const Value& value, std::string& out, std::string& error);

/**
 * @brief \@brief Read `format` from input[pos..]; on success advance pos and set value
 *        (unless skipped).
 *
 * False on mismatch with a message.
 */
bool scanValue(const Format& format, const std::string& input, std::size_t& pos, Value& value,
               std::string& error);

/**
 * @brief \@brief Checksum of bytes, as the named StreamDevice checksum; false if
 *        unknown.
 *
 * `bytes` is the checksum's width in bytes (1, 2 or 4).
 */
bool checksum(const std::string& name, const std::string& data, uint32_t& sum, int& bytes);

/**
 * @brief \@brief The bytes of an out command for `value` (every format prints the same
 *        value), with checksums over the bytes before them.
 */
bool buildMessage(const std::vector<Item>& items, const Value& value, std::string& out, std::string& error);

/**
 * @brief \@brief Match an in command against one input message (without its
 *        terminator).
 *
 * `stored` tells whether a format stored a value (all but %*...). Text left
 * over is an error when `extraInputError`.
 */
bool matchMessage(const std::vector<Item>& items, const std::string& input, bool extraInputError,
                  Value& value, bool& stored, std::string& error);

/**
 * @brief \@brief Printable form of device text for messages (\\\r, \\\n,
 *        \\\xHH).
 */
std::string printable(const std::string& bytes);

} // namespace stream
} // namespace paras

#endif
