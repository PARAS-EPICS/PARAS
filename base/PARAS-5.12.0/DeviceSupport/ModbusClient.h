/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_MODBUS_CLIENT_H
#define PARAS_MODBUS_CLIENT_H

/**
 * @file ModbusClient.h
 * @brief Modbus TCP client connections for the IOC device support.
 *
 * One Connection per host:port, shared by every record that names it, with
 * one task that owns the socket. Records never wait on the network:
 *
 *   inputs   register a poll block (unit, table, address, count, period).
 *            The task reads every block when it is due and keeps the latest
 *            registers/bits; records with the same block share it. When a
 *            block's data change (or its state changes, e.g. the device
 *            goes away) the task calls scanIoRequest() on the block, so
 *            SCAN "I/O Intr" records process on change; periodic records
 *            read the latest data.
 *   outputs  queue a write; the task sends it before the next poll. A write
 *            to a disconnected device is refused (not queued for later: a
 *            stale setpoint must not reach a device when it comes back).
 *
 * The task connects on demand and reconnects with back-off (0.5 s doubling
 * to 10 s). A timeout or a malformed response closes the connection, since
 * a late response would otherwise be read as the answer to the next
 * request. Modbus exception responses keep the connection.
 *
 * Connections live until the program exits and are never destroyed: their
 * task runs detached, so no static destructor can free state it still uses.
 */

#include "ModbusProtocol.h"
#include "IoScan.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace pva { namespace osal { class IMutex; class ITcpSocket; } }

namespace paras {
namespace modbus {

/** @brief State of a poll block or of a write, as the records see it. */
struct Status
{
    /**
     * @brief The state of a poll block's data: not read yet, valid, or why not.
     */
    enum Kind { Pending, Valid, NoConnection, Timeout, ModbusException, BadResponse };
    Kind kind;
    std::string detail;
    /** @brief Not read yet. */
    Status() : kind(Pending) {}
};

/**
 * @brief A block of coils or registers read together at one poll rate; the
 *        records on it take their values from the data read.
 */
struct PollBlock
{
    uint8_t unit;
    Table table;
    uint16_t address;
    uint16_t count;
    int pollMs;              ///< -1: read once (and after each write)
    int timeoutMs;
    paras::IoScanList scanList;

    /** @brief Guarded by the connection mutex. */
    std::vector<uint16_t> registers;
    std::vector<bool> bits;
    Status status;
    uint64_t updates;        ///< successful reads with changed data
    int64_t nextDueMs;

    /** @brief Holding register 0, one register, every 100 ms, timeout 1 s. */
    PollBlock(const std::string& name)
        : unit(1), table(HoldingRegisters), address(0), count(1), pollMs(100), timeoutMs(1000),
          scanList(name), updates(0), nextDueMs(0) {}
};

/** @brief Result of one write, shared between the record and the task. */
struct WriteResult
{
    Status status;
    uint64_t completed;
    /** @brief Not completed. */
    WriteResult() : completed(0) {}
};

/** @brief Counters of one connection, for reports (Connection::allStats()). */
struct ConnectionStats
{
    std::string address;
    bool connected;
    std::string lastError;
    uint64_t requests, responses, exceptions, timeouts, reconnects, writes;
    std::size_t blocks;
};

/**
 * @brief One Modbus/TCP server (host:port) and its task: polls the blocks due,
 *        sends the queued writes, reconnects when the connection drops.
 */
class Connection
{
public:
    /**
     * @brief The connection for host:port, created (and its task started) on
     *        first use.
     */
    static Connection* get(const std::string& host, uint16_t port);
    static std::vector<ConnectionStats> allStats();

    /**
     * @brief An input block; an identical existing block is shared.
     *
     * Never null.
     */
    PollBlock* addPoll(uint8_t unit, Table table, uint16_t address, uint16_t count, int pollMs,
                       int timeoutMs);

    /** @brief Copy a block's data and status (under the connection lock). */
    Status snapshot(const PollBlock* block, std::vector<uint16_t>& registers,
                    std::vector<bool>& bits) const;

    /**
     * @brief Queue a write.
     *
     * Registers (FC 6 for one, FC 16 for several), coils (FC 5). With bitMask
     * != 0 the task reads the register and writes it back with only the masked
     * bits changed (FC 3 then FC 6). `result` is updated when the device
     * answers. False (nothing queued, result set) when the device is not
     * connected.
     */
    bool queueWrite(uint8_t unit, Table table, uint16_t address,
                    const std::vector<uint16_t>& registers, bool coil, uint16_t bitMask,
                    int timeoutMs, const std::shared_ptr<WriteResult>& result);

    /**
     * @brief Wait (bounded) until a block has been read once or failed, for the
     *        initial readback of output records.
     */
    Status waitFirstRead(const PollBlock* block, int timeoutMs) const;

    /**
     * @brief True when `result` has completed past `before`; `status` is its
     *        state (read under the connection lock).
     */
    bool writeStatus(const WriteResult& result, uint64_t before, Status& status) const;

    bool connected() const;
    /** @brief "host:port". */
    std::string address() const { return host_ + ":" + std::to_string(port_); }

private:
    Connection(const std::string& host, uint16_t port);
    void run();
    bool ensureConnected(int64_t now);
    void disconnect(const std::string& reason);
    void pollDue(int64_t now);
    void sendWrites();
    /** @brief One request/response; false when the connection was lost. */
    bool transact(const Frame& request, uint8_t unit, Function function, uint16_t count,
                  int timeoutMs, Response& response);
    void setBlockStatus(PollBlock& block, Status::Kind kind, const std::string& detail);

    /**
     * @brief A write waiting for the connection task: unit, table, address and
     *        the registers (or the coil) to write.
     */
    struct PendingWrite
    {
        uint8_t unit;
        Table table;
        uint16_t address;
        std::vector<uint16_t> registers;
        bool coil;
        uint16_t bitMask;
        int timeoutMs;
        std::shared_ptr<WriteResult> result;
    };

    std::string host_;
    uint16_t port_;
    pva::osal::IMutex* mutex_;
    pva::osal::ITcpSocket* socket_;          ///< owned by the task
    std::vector<PollBlock*> blocks_;
    std::vector<PendingWrite> writes_;
    bool connected_;
    bool everAttempted_;
    std::string lastError_;
    uint16_t transaction_;
    int64_t nextConnectMs_;
    int backoffMs_;
    ConnectionStats stats_;
};

} // namespace modbus
} // namespace paras

#endif
