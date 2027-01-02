/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_MODBUS_PROTOCOL_H
#define PARAS_MODBUS_PROTOCOL_H

/**
 * @file ModbusProtocol.h
 * @brief Modbus TCP application protocol (Modbus Application Protocol V1.1b3
 *        and Modbus Messaging on TCP/IP V1.0b): frames, data types and the
 *        record link.
 *
 * Pure functions, no sockets and no threads: used by the IOC device support
 * (ModbusClient.cpp, DevModbus.cpp) and by the server program
 * (tools/modbus/paras_modbus_server.cpp), and tested on their own
 * (tests/ModbusProtocolTest.cpp).
 *
 * ADU = MBAP header (7 bytes) + PDU:
 *   transaction id (2) | protocol id (2) = 0 | length (2) = unit + PDU |
 *   unit id (1) | function (1) | data (n)
 * All 16-bit fields are big-endian. Addresses are protocol addresses,
 * starting at 0 (register "40001" in the 1-based convention is address 0
 * of the holding registers).
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace paras {
namespace modbus {

/** @brief The Modbus function codes PARAS uses. */
enum Function
{
    ReadCoils = 1,
    ReadDiscreteInputs = 2,
    ReadHoldingRegisters = 3,
    ReadInputRegisters = 4,
    WriteSingleCoil = 5,
    WriteSingleRegister = 6,
    WriteMultipleCoils = 15,
    WriteMultipleRegisters = 16
};

/** @brief The Modbus exception codes. */
enum Exception
{
    IllegalFunction = 1,
    IllegalDataAddress = 2,
    IllegalDataValue = 3,
    ServerDeviceFailure = 4,
    Acknowledge = 5,
    ServerDeviceBusy = 6,
    GatewayPathUnavailable = 10,
    GatewayTargetFailedToRespond = 11
};

const char* exceptionName(int code);

/** @brief The four Modbus data tables. */
enum Table { Coils, DiscreteInputs, HoldingRegisters, InputRegisters };

const char* tableName(Table table);
bool isBitTable(Table table);

/** @brief Maximum quantities per request (specification limits). */
const int kMaxReadBits = 2000;
const int kMaxReadRegisters = 125;
const int kMaxWriteBits = 1968;
const int kMaxWriteRegisters = 123;
const std::size_t kMbapSize = 7;
const std::size_t kMaxAduSize = 260;

/* ---- Data types ------------------------------------------------------------ */

/**
 * @brief How the registers of a value are read: a bit, a 16, 32 or 64-bit
 *        integer, or a float.
 */
enum DataType
{
    TypeBit,        ///< coil / discrete input, or one bit of a register (bit=n)
    TypeUInt16,
    TypeInt16,
    TypeUInt32,
    TypeInt32,
    TypeFloat32,
    TypeFloat64,
    TypeBcd16       ///< 4 BCD digits in one register (meters, older PLCs)
};

/**
 * @brief Word and byte order of multi-register values, named by the order in
 * which the bytes A (most significant) .. D appear on the wire:
 *   ABCD  big-endian, high word first (Modbus convention, the default)
 *   CDAB  low word first ("word swap"; many PLCs and meters)
 *   BADC  bytes swapped within each word
 *   DCBA  little-endian
 * For 64-bit values the same pattern is applied to the four words
 * (ABCD = word 0 most significant).
 */
enum WordOrder { OrderABCD, OrderCDAB, OrderBADC, OrderDCBA };

int registersFor(DataType type);          ///< 0 for TypeBit
const char* typeName(DataType type);
bool isFloatType(DataType type);

/** @brief Registers (as on the wire, one uint16 per register) <-> value. */
double decodeNumber(const uint16_t* regs, DataType type, WordOrder order);
int64_t decodeInteger(const uint16_t* regs, DataType type, WordOrder order);
/**
 * @brief Fills registersFor(type) registers; false when `value` does not fit
 *        the type (out of range, BCD digit overflow, not finite for integers).
 */
bool encodeNumber(double value, DataType type, WordOrder order, uint16_t* regs);

/* ---- Frames -------------------------------------------------------------------- */

typedef std::vector<uint8_t> Frame;

Frame readRequest(uint16_t transaction, uint8_t unit, Function function,
                  uint16_t address, uint16_t count);
Frame writeSingleCoilRequest(uint16_t transaction, uint8_t unit, uint16_t address, bool on);
Frame writeSingleRegisterRequest(uint16_t transaction, uint8_t unit, uint16_t address,
                                 uint16_t value);
Frame writeMultipleRegistersRequest(uint16_t transaction, uint8_t unit, uint16_t address,
                                    const std::vector<uint16_t>& values);
Frame writeMultipleCoilsRequest(uint16_t transaction, uint8_t unit, uint16_t address,
                                const std::vector<bool>& values);

/**
 * @brief MBAP header: the number of bytes that follow it (PDU length = length -
 *        1).
 *
 * False when the protocol id is not 0 or the length is out of range.
 */
struct Mbap
{
    uint16_t transaction;
    uint16_t protocol;
    uint16_t length;      ///< unit id + PDU
    uint8_t unit;
};
bool parseMbap(const uint8_t* data, Mbap& header);

/**
 * @brief Response to a request built above.
 *
 * `adu` is the complete frame. ok == false: `exception` holds the Modbus
 * exception code (> 0), or 0 when the frame is malformed (wrong function, size,
 * transaction or unit), with `error` describing it.
 */
struct Response
{
    bool ok;
    int exception;
    std::string error;
    std::vector<uint16_t> registers;   ///< read registers
    std::vector<bool> bits;            ///< read coils / discrete inputs
};
Response parseResponse(const Frame& adu, uint16_t transaction, uint8_t unit,
                       Function function, uint16_t count);

/* ---- Server side (tools/modbus/paras_modbus_server.cpp) ------------------------- */

/**
 * @brief The data model a server answers from.
 *
 * Each table is a plain array.
 */
struct DataModel
{
    std::vector<bool> coils, discreteInputs;
    std::vector<uint16_t> holdingRegisters, inputRegisters;
    explicit DataModel(std::size_t size = 10000)
        : coils(size), discreteInputs(size), holdingRegisters(size), inputRegisters(size) {}
};

/**
 * @brief Build the response ADU to one request ADU (MBAP + PDU) against
 *        `model`: function codes 1-6, 15, 16; exceptions 1 (unknown function),
 *        2 (address outside the model), 3 (bad quantity or value).
 *
 * Returns an empty frame when the request is malformed beyond answering (the
 * server closes the connection, as the specification allows).
 */
Frame serve(const Frame& request, DataModel& model);

/* ---- Record link ------------------------------------------------------------- */

/**
 * @brief INP / OUT link of the Modbus TCP device support:
 *
 *   \@host[:port] [unit=N] table=HR|IR|COIL|DI addr=N [type=T] [order=ABCD]
 *                [bit=N] [poll=ms] [timeout=ms]
 *
 *   host     IPv4 address or host name; port defaults to 502
 *   unit     unit identifier 0..255 (default 1; 255 for many TCP devices)
 *   table    HR holding registers, IR input registers, COIL coils,
 *            DI discrete inputs
 *   addr     protocol address (0-based); "addr=40001" is NOT translated
 *   type     UINT16 (default for registers), INT16, UINT32, INT32, FLOAT32,
 *            FLOAT64, BCD16, BIT (default for COIL/DI)
 *   order    ABCD (default), CDAB, BADC, DCBA for 32/64-bit types
 *   bit      0..15: one bit of a register (bi/bo/longin; bo writes it with
 *            a read-modify-write of the register)
 *   poll     input polling period in ms (default 100); the connection
 *            polls, records read the latest value (any SCAN; I/O Intr
 *            processes on change)
 *   timeout  response timeout in ms (default 1000)
 *
 * Example: @192.168.1.20:502 unit=1 table=HR addr=100 type=FLOAT32 order=CDAB
 */
struct Link
{
    std::string host;
    uint16_t port;
    uint8_t unit;
    Table table;
    uint16_t address;
    DataType type;
    WordOrder order;
    int bit;          ///< -1: whole value
    int pollMs;
    int timeoutMs;
    /**
     * @brief Port 502, unit 1, one holding register at 0 as UINT16, polled
     *        every 100 ms with a 1 s timeout.
     */
    Link() : port(502), unit(1), table(HoldingRegisters), address(0), type(TypeUInt16),
             order(OrderABCD), bit(-1), pollMs(100), timeoutMs(1000) {}
};

/**
 * @brief Parse a link; false with `error` set when it is invalid.
 *
 * `output` checks that the table is writable (HR or COIL).
 */
bool parseLink(const std::string& text, bool output, Link& link, std::string& error);
std::string describeLink(const Link& link);

} // namespace modbus
} // namespace paras

#endif
