// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ModbusClient.cpp
 * @brief Modbus TCP connections (ModbusClient.h): one task per host:port sends
 *        queued writes, then reads every poll block that is due, and calls
 *        scanIoRequest() on blocks whose data or state changed.
 *
 * On an error it disconnects, marks every block's status, and reconnects later.
 */
#include "ModbusClient.h"

#include "OSALMutex.h"
#include "OSALSocket.h"
#include "OSALTask.h"
#include "OSALTime.h"
#include "../PVA/PVALog.h"

#include <algorithm>
#include <cstdint>

namespace paras {
namespace modbus {

namespace {

/** @brief Monotonic milliseconds. */
int64_t nowMs()
{
    return static_cast<int64_t>(pva::osal::monotonicMilliseconds());
}

/**
 * @brief The registry of connections.
 *
 * Never freed (see the header).
 */
struct Registry
{
    pva::osal::IMutex* mutex;
    std::vector<Connection*> connections;
    /** @brief An empty registry with its mutex. */
    Registry() : mutex(pva::osal::createMutex()) {}
};

/** @brief The connections by host:port (never destroyed). */
Registry& registry()
{
    static Registry* r = new Registry();
    return *r;
}

/**
 * @brief The read function code for a table (coils 1, discrete inputs 2,
 *        holding registers 3, input registers 4).
 */
Function readFunction(Table table)
{
    switch(table)
    {
    case Coils: return ReadCoils;
    case DiscreteInputs: return ReadDiscreteInputs;
    case HoldingRegisters: return ReadHoldingRegisters;
    default: return ReadInputRegisters;
    }
}

/**
 * @brief A TCP send or receive may move fewer bytes than asked: loop until the
 *        whole Modbus frame is through (or the socket fails).
 */
bool sendAll(pva::osal::ITcpSocket* s, const Frame& f)
{
    std::size_t sent = 0;
    while(sent < f.size())
    {
        const int n = s->send(f.data() + sent, f.size() - sent);
        if(n <= 0)
            return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

/**
 * @brief Receive exactly `size` bytes.
 *
 * @return false when the connection closed or failed first
 */
bool receiveAll(pva::osal::ITcpSocket* s, uint8_t* data, std::size_t size)
{
    std::size_t got = 0;
    while(got < size)
    {
        const int n = s->receive(data + got, size - got);
        if(n <= 0)
            return false;
        got += static_cast<std::size_t>(n);
    }
    return true;
}

} // namespace

/**
 * @brief One Connection per host:port for the whole IOC, created on first use.
 */
Connection* Connection::get(const std::string& host, uint16_t port)
{
    Registry& r = registry();
    pva::osal::LockGuard guard(*r.mutex);
    for(std::size_t i = 0; i < r.connections.size(); ++i)
        if(r.connections[i]->host_ == host && r.connections[i]->port_ == port)
            return r.connections[i];
    Connection* c = new Connection(host, port);
    r.connections.push_back(c);
    pva::osal::ITask* task = pva::osal::createTask([c]() { c->run(); }, "PARASModbus", 0, pva::osal::kPriorityDevice);
    if(task == 0 || !task->startDetached())
        PVA_LOG(LogLevel::ERROR, "Modbus %s: cannot start the connection task", c->address().c_str());
    return c;
}

/**
 * @brief Counters of every connection, for the Modbus report (DevModbus.cpp).
 */
std::vector<ConnectionStats> Connection::allStats()
{
    std::vector<ConnectionStats> out;
    Registry& r = registry();
    pva::osal::LockGuard guard(*r.mutex);
    for(std::size_t i = 0; i < r.connections.size(); ++i)
    {
        Connection* c = r.connections[i];
        pva::osal::LockGuard g(*c->mutex_);
        ConnectionStats s = c->stats_;
        s.address = c->address();
        s.connected = c->connected_;
        s.lastError = c->lastError_;
        s.blocks = c->blocks_.size();
        out.push_back(s);
    }
    return out;
}

/**
 * @brief A connection to host:port, not yet connected; its task connects with a
 *        growing back-off (from 500 ms).
 */
Connection::Connection(const std::string& host, uint16_t port)
    : host_(host), port_(port), mutex_(pva::osal::createMutex()), socket_(0), connected_(false),
      everAttempted_(false), transaction_(0), nextConnectMs_(0), backoffMs_(500)
{
    stats_.connected = false;
    stats_.requests = stats_.responses = stats_.exceptions = stats_.timeouts = 0;
    stats_.reconnects = stats_.writes = 0;
    stats_.blocks = 0;
}

/**
 * @brief A poll block for a record's registers.
 *
 * Records asking for the same registers at the same period share one block (the
 * longest timeout wins).
 */
PollBlock* Connection::addPoll(uint8_t unit, Table table, uint16_t address, uint16_t count,
                               int pollMs, int timeoutMs)
{
    pva::osal::LockGuard guard(*mutex_);
    for(std::size_t i = 0; i < blocks_.size(); ++i)
    {
        PollBlock* b = blocks_[i];
        if(b->unit == unit && b->table == table && b->address == address && b->count == count &&
           b->pollMs == pollMs)
        {
            b->timeoutMs = std::max(b->timeoutMs, timeoutMs);
            return b;
        }
    }
    PollBlock* b = new PollBlock("modbus " + this->address() + " " + tableName(table) + " " +
                                 std::to_string(address));
    b->unit = unit;
    b->table = table;
    b->address = address;
    b->count = count;
    b->pollMs = pollMs;
    b->timeoutMs = timeoutMs;
    b->nextDueMs = 0;
    if(connected_ || !everAttempted_)
        b->status.kind = Status::Pending;
    else
    {
        b->status.kind = Status::NoConnection;
        b->status.detail = lastError_;
    }
    blocks_.push_back(b);
    return b;
}

Status Connection::snapshot(const PollBlock* block, std::vector<uint16_t>& registers,
                            std::vector<bool>& bits) const
{
    pva::osal::LockGuard guard(*mutex_);
    registers = block->registers;
    bits = block->bits;
    return block->status;
}

/**
 * @brief At record init: wait (up to timeoutMs) until the block has been read
 *        once, so outputs can start from the device's value.
 */
Status Connection::waitFirstRead(const PollBlock* block, int timeoutMs) const
{
    const int64_t end = nowMs() + timeoutMs;
    for(;;)
    {
        {
            pva::osal::LockGuard guard(*mutex_);
            if(block->status.kind != Status::Pending)
                return block->status;
        }
        if(nowMs() >= end)
            break;
        pva::osal::sleepMilliseconds(10);
    }
    Status s;
    s.kind = Status::Timeout;
    s.detail = "no initial readback within " + std::to_string(timeoutMs) + " ms";
    return s;
}

/**
 * @brief Queue a write for the task.
 *
 * Refused while disconnected (a stale setpoint is never sent later by
 * surprise).
 */
bool Connection::queueWrite(uint8_t unit, Table table, uint16_t address,
                            const std::vector<uint16_t>& registers, bool coil, uint16_t bitMask,
                            int timeoutMs, const std::shared_ptr<WriteResult>& result)
{
    pva::osal::LockGuard guard(*mutex_);
    if(!connected_)
    {
        result->status.kind = Status::NoConnection;
        result->status.detail = "not connected to " + this->address() +
                                (lastError_.empty() ? std::string() : ": " + lastError_);
        return false;
    }
    PendingWrite w;
    w.unit = unit;
    w.table = table;
    w.address = address;
    w.registers = registers;
    w.coil = coil;
    w.bitMask = bitMask;
    w.timeoutMs = timeoutMs;
    w.result = result;
    result->status.kind = Status::Pending;
    result->status.detail.clear();
    writes_.push_back(w);
    return true;
}

bool Connection::writeStatus(const WriteResult& result, uint64_t before, Status& status) const
{
    pva::osal::LockGuard guard(*mutex_);
    status = result.status;
    return result.completed != before;
}

/** @brief True while the TCP connection is up. */
bool Connection::connected() const
{
    pva::osal::LockGuard guard(*mutex_);
    return connected_;
}

/* ---- Connection task -------------------------------------------------------------- */

/**
 * @brief Set a poll block's status (the mutex held); a change wakes its I/O
 *        Intr records so the alarm shows at once.
 */
void Connection::setBlockStatus(PollBlock& b, Status::Kind kind, const std::string& detail)
{
    /* Caller holds the mutex. A change of state processes I/O Intr records,
     * so they show the alarm (or its end) without waiting for new data. */
    const bool changed = b.status.kind != kind || b.status.detail != detail;
    b.status.kind = kind;
    b.status.detail = detail;
    if(changed)
        paras::scanIoRequest(&b.scanList);
}

/**
 * @brief Close the socket and mark every block disconnected, which processes
 *        their I/O Intr records so they show the alarm.
 */
void Connection::disconnect(const std::string& reason)
{
    if(socket_ != 0)
    {
        socket_->close();
        delete socket_;
        socket_ = 0;
    }
    pva::osal::LockGuard guard(*mutex_);
    if(connected_)
        PVA_LOG(LogLevel::WARN, "Modbus %s: disconnected: %s", address().c_str(), reason.c_str());
    connected_ = false;
    lastError_ = reason;
    for(std::size_t i = 0; i < blocks_.size(); ++i)
        setBlockStatus(*blocks_[i], Status::NoConnection, reason);
    for(std::size_t i = 0; i < writes_.size(); ++i)
    {
        writes_[i].result->status.kind = Status::NoConnection;
        writes_[i].result->status.detail = reason;
        ++writes_[i].result->completed;
    }
    writes_.clear();
}

/**
 * @brief Connect on demand; after a failure wait (back-off, doubling up to 10
 *        s) before the next try, so a device that is off is not flooded.
 */
bool Connection::ensureConnected(int64_t now)
{
    if(socket_ != 0)
        return true;
    if(now < nextConnectMs_)
        return false;
    int timeoutMs = 1000;
    {
        pva::osal::LockGuard guard(*mutex_);
        for(std::size_t i = 0; i < blocks_.size(); ++i)
            timeoutMs = std::max(timeoutMs, blocks_[i]->timeoutMs);
    }
    pva::osal::ITcpSocket* s = pva::osal::createTcpSocket();
    const bool ok = s != 0 && s->connect(host_.c_str(), port_, timeoutMs);
    {
        pva::osal::LockGuard guard(*mutex_);
        everAttempted_ = true;
    }
    if(!ok)
    {
        delete s;
        const std::string reason = "cannot connect to " + address();
        {
            pva::osal::LockGuard guard(*mutex_);
            if(lastError_ != reason)
                PVA_LOG(LogLevel::WARN, "Modbus %s; retrying (back-off up to 10 s)", reason.c_str());
            lastError_ = reason;
            for(std::size_t i = 0; i < blocks_.size(); ++i)
                setBlockStatus(*blocks_[i], Status::NoConnection, reason);
        }
        nextConnectMs_ = now + backoffMs_;
        backoffMs_ = std::min(backoffMs_ * 2, 10000);
        return false;
    }
    s->setSendTimeoutMilliseconds(timeoutMs);
    socket_ = s;
    backoffMs_ = 500;
    pva::osal::LockGuard guard(*mutex_);
    connected_ = true;
    ++stats_.reconnects;
    lastError_.clear();
    PVA_LOG(LogLevel::INFO, "Modbus %s: connected", address().c_str());
    return true;
}

/**
 * @brief One request and its response.
 *
 * Modbus TCP puts a transaction id in the header (MBAP); the response must
 * carry the same id, unit and function, or it is not the answer to this
 * request.
 */
bool Connection::transact(const Frame& request, uint8_t unit, Function function, uint16_t count,
                          int timeoutMs, Response& response)
{
    {
        pva::osal::LockGuard guard(*mutex_);
        ++stats_.requests;
    }
    /* The OSAL receive timeout has whole-second resolution. */
    socket_->setReceiveTimeoutSeconds((timeoutMs + 999) / 1000);
    const uint16_t transaction = static_cast<uint16_t>((request[0] << 8) | request[1]);
    Frame adu(kMbapSize);
    if(!sendAll(socket_, request))
    {
        disconnect("send failed");
        return false;
    }
    Mbap h;
    if(!receiveAll(socket_, adu.data(), kMbapSize))
    {
        {
            pva::osal::LockGuard guard(*mutex_);
            ++stats_.timeouts;
        }
        disconnect("no response within " + std::to_string(timeoutMs) + " ms");
        return false;
    }
    if(!parseMbap(adu.data(), h))
    {
        disconnect("malformed MBAP header");
        return false;
    }
    adu.resize(6u + h.length);
    if(!receiveAll(socket_, adu.data() + kMbapSize, adu.size() - kMbapSize))
    {
        disconnect("response truncated");
        return false;
    }
    response = parseResponse(adu, transaction, unit, function, count);
    pva::osal::LockGuard guard(*mutex_);
    ++stats_.responses;
    if(!response.ok && response.exception > 0)
        ++stats_.exceptions;
    if(!response.ok && response.exception == 0)
    {
        /* A response we cannot match leaves the stream position unknown. */
        mutex_->unlock();
        disconnect(response.error);
        mutex_->lock();
        return false;
    }
    return true;
}

/**
 * @brief Send the queued writes, one transaction each, recording each result
 *        for the record that asked.
 */
void Connection::sendWrites()
{
    for(;;)
    {
        PendingWrite w;
        {
            pva::osal::LockGuard guard(*mutex_);
            if(writes_.empty() || !connected_)
                return;
            w = writes_.front();
            writes_.erase(writes_.begin());
        }
        Status result;
        result.kind = Status::Valid;
        std::vector<uint16_t> values = w.registers;
        bool lost = false;
        if(w.bitMask != 0)
        {
            /* Read-modify-write of one register (bo with bit=). */
            Response r;
            const uint16_t t = ++transaction_;
            if(!transact(readRequest(t, w.unit, ReadHoldingRegisters, w.address, 1), w.unit,
                         ReadHoldingRegisters, 1, w.timeoutMs, r))
                lost = true;
            else if(!r.ok)
            {
                result.kind = Status::ModbusException;
                result.detail = "read for bit write: " + r.error;
            }
            else
                values[0] = static_cast<uint16_t>((r.registers[0] & ~w.bitMask) | (values[0] & w.bitMask));
        }
        if(!lost && result.kind == Status::Valid)
        {
            Response r;
            const uint16_t t = ++transaction_;
            Function f;
            Frame request;
            if(w.coil)
            {
                f = WriteSingleCoil;
                request = writeSingleCoilRequest(t, w.unit, w.address, values[0] != 0);
            }
            else if(values.size() == 1)
            {
                f = WriteSingleRegister;
                request = writeSingleRegisterRequest(t, w.unit, w.address, values[0]);
            }
            else
            {
                f = WriteMultipleRegisters;
                request = writeMultipleRegistersRequest(t, w.unit, w.address, values);
            }
            if(!transact(request, w.unit, f, static_cast<uint16_t>(values.size()), w.timeoutMs, r))
                lost = true;
            else if(!r.ok)
            {
                result.kind = Status::ModbusException;
                result.detail = r.error;
            }
        }
        pva::osal::LockGuard guard(*mutex_);
        if(lost)
        {
            result.kind = Status::NoConnection;
            result.detail = lastError_;
        }
        else
            ++stats_.writes;
        if(result.kind == Status::ModbusException)
            PVA_LOG(LogLevel::WARN, "Modbus %s: write unit %d %s %u: %s", address().c_str(),
                    static_cast<int>(w.unit), tableName(w.table), static_cast<unsigned>(w.address),
                    result.detail.c_str());
        w.result->status = result;
        ++w.result->completed;
        /* Read back soon: the next poll of an overlapping block shows the
         * written value. */
        for(std::size_t i = 0; i < blocks_.size(); ++i)
            if(blocks_[i]->unit == w.unit && blocks_[i]->table == w.table &&
               w.address < blocks_[i]->address + blocks_[i]->count &&
               blocks_[i]->address < w.address + values.size())
                blocks_[i]->nextDueMs = 0;
        if(lost)
            return;
    }
}

/**
 * @brief Read every block whose period has elapsed; a block whose data or
 *        status changed triggers its I/O Intr records.
 *
 * Writes queued meanwhile go first.
 */
void Connection::pollDue(int64_t now)
{
    std::vector<PollBlock*> due;
    {
        pva::osal::LockGuard guard(*mutex_);
        for(std::size_t i = 0; i < blocks_.size(); ++i)
            if(blocks_[i]->nextDueMs <= now)
                due.push_back(blocks_[i]);
    }
    for(std::size_t i = 0; i < due.size(); ++i)
    {
        PollBlock& b = *due[i];
        const Function f = readFunction(b.table);
        Response r;
        const uint16_t t = ++transaction_;
        if(!transact(readRequest(t, b.unit, f, b.address, b.count), b.unit, f, b.count, b.timeoutMs, r))
            return;   // connection lost: every block now says so
        pva::osal::LockGuard guard(*mutex_);
        b.nextDueMs = b.pollMs < 0 ? INT64_MAX : now + b.pollMs;
        if(!r.ok)
        {
            setBlockStatus(b, Status::ModbusException, r.error);
            continue;
        }
        const bool changed = b.status.kind != Status::Valid || r.registers != b.registers || r.bits != b.bits;
        b.registers.swap(r.registers);
        b.bits.swap(r.bits);
        if(changed)
            ++b.updates;
        b.status.kind = Status::Valid;
        b.status.detail.clear();
        if(changed)
            paras::scanIoRequest(&b.scanList);
        /* Writes waiting behind a long poll cycle go first. */
        if(!writes_.empty())
            break;
    }
}

/**
 * @brief The connection's task: connect if needed, send queued writes, read the
 *        poll blocks that are due, then sleep until the next is due or a write
 *        arrives.
 */
void Connection::run()
{
    for(;;)
    {
        const int64_t now = nowMs();
        bool haveWork;
        {
            pva::osal::LockGuard guard(*mutex_);
            haveWork = !blocks_.empty() || !writes_.empty();
        }
        if(haveWork && ensureConnected(now))
        {
            sendWrites();
            if(socket_ != 0)
                pollDue(nowMs());
        }
        /* Idle until the next block is due, a write is queued, or a
         * reconnect attempt; 5 ms resolution keeps writes prompt. */
        pva::osal::sleepMilliseconds(5);
    }
}

} // namespace modbus
} // namespace paras
