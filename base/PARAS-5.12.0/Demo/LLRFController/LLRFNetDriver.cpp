// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file LLRFNetDriver.cpp
 * @brief LLRF driver for an external controller model over TCP: see
 *        LLRFNetDriver.h.
 *
 * Uses only the OSAL (task, mutex, TCP client socket, clock), so it runs on
 * every PARAS OS whose OSAL socket implements connect().
 */
#include "LLRFNetDriver.h"

#include "OSALTime.h"
#include "../../PVA/PVALog.h"

#include <cstdlib>
#include <cstring>

namespace llrf {

namespace {

const char kDefaultHost[] = "127.0.0.1";
const uint16_t kDefaultPort = 29900;
const uint16_t kTypeFrame = 1;
const uint16_t kTypeWrite = 2;
const std::size_t kHeaderBytes = 12;
const std::size_t kFramePayload =
    8 + 4 * REG_COUNT + 2 * CH_COUNT * kSamples;
const int kConnectTimeoutMs = 1000;
const int kReceiveTimeoutS = 5;           ///< no frame for 5 s: drop and reconnect

/**
 * @brief Receives at the priority of message-based device I/O (OSALTask.h).
 */
const int kNetTaskPriority = pva::osal::kPriorityDevice;

/**
 * @brief Little-endian helpers: the protocol and both supported CPUs are LE,
 *        but the bytes are assembled explicitly so alignment never matters.
 */
uint32_t getU32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

/** @brief A little-endian 16-bit value. */
uint16_t getU16(const uint8_t* p)
{
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

/** @brief Store a 32-bit value little-endian. */
void putU32(uint8_t* p, uint32_t v)
{
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
    p[2] = static_cast<uint8_t>(v >> 16);
    p[3] = static_cast<uint8_t>(v >> 24);
}

} // namespace

/**
 * @brief "net" (address from PARAS_LLRF_NET, else 127.0.0.1:29900) or
 *        "net:\<IPv4 address>:\<port>".
 */
bool NetDriver::parseDevice(const std::string& device, std::string& host,
                            uint16_t& port, std::string& error)
{
    host = kDefaultHost;
    port = kDefaultPort;
    if(device == "net")
    {
        /* Address from the environment (Linux and the RTOS POSIX simulators),
         * so one database serves both; a board has none and uses the default. */
        const char* env = std::getenv("PARAS_LLRF_NET");
        if(env == 0 || *env == '\0')
            return true;
        return parseDevice(std::string("net:") + env, host, port, error);
    }
    if(device.compare(0, 4, "net:") != 0)
    {
        error = "not a net device";
        return false;
    }
    const std::string rest = device.substr(4);
    const std::size_t colon = rest.rfind(':');
    if(colon == std::string::npos || colon == 0 || colon + 1 >= rest.size())
    {
        error = "net device must be net:<IPv4 address>:<port>, got '" + device + "'";
        return false;
    }
    char* end = 0;
    const long p = std::strtol(rest.c_str() + colon + 1, &end, 10);
    if(*end != '\0' || p <= 0 || p > 65535)
    {
        error = "net device '" + device + "': bad port";
        return false;
    }
    host = rest.substr(0, colon);
    port = static_cast<uint16_t>(p);
    return true;
}

/**
 * @brief Register defaults until the IOC writes: RF off, open loop, 100 %
 *        field, and the phase rotation that compensates the model's -37 degree
 *        cable.
 */
NetDriver::NetDriver(const std::string& device)
    : handler_(0), handlerArg_(0),
      mutex_(pva::osal::createMutex()),
      task_(0),
      running_(false),
      newest_(new Frame()), work_(new Frame()), taken_(true),
      rxSamples_(new int16_t[CH_COUNT * kSamples])
{
    std::string error;
    parseDevice(device, host_, port_, error);   // validated by createDriver()
    description_ = "LLRF controller model over TCP " + host_ + ":" + std::to_string(port_);

    std::memset(regs_, 0, sizeof regs_);
    std::memset(pending_, 0, sizeof pending_);
    std::memset(pendingValue_, 0, sizeof pendingValue_);
    /* Defaults until the IOC writes: RF off, open loop, 100 % field. */
    regs_[REG_AMPL_SP] = 100000;
    regs_[REG_PHASE_ROTATION] = 37000;     // compensates the model's -37 deg cable
}

/** @brief Stops the receive task and closes the connection. */
NetDriver::~NetDriver()
{
    running_ = false;
    if(task_ != 0)
    {
        task_->join();
        delete task_;
    }
    delete newest_;
    delete work_;
    delete[] rxSamples_;
    delete mutex_;
}

void NetDriver::setInterruptHandler(InterruptHandler handler, void* arg)
{
    handler_ = handler;
    handlerArg_ = arg;
}

/** @brief Start the connection task (once). */
bool NetDriver::start(std::string& error)
{
    if(running_)
        return true;
    if(mutex_ == 0)
    {
        error = "cannot create the driver's mutex";
        return false;
    }
    running_ = true;
    /* The task may be created before the scheduler and network run (FreeRTOS
     * loads the database in main()); it only connects once it runs. */
    task_ = pva::osal::createTask([this]() { run(); }, "LLRFNet", 0, kNetTaskPriority);
    if(task_ == 0 || !task_->start())
    {
        running_ = false;
        error = "cannot start the driver's task";
        return false;
    }
    return true;
}

/** @brief A register, as last received. */
bool NetDriver::readRegister(Register reg, int32_t& value)
{
    if(reg <= 0 || reg >= REG_COUNT)
        return false;
    pva::osal::LockGuard g(*mutex_);
    value = reg == REG_FAULT_RESET ? 0 : regs_[reg];
    return true;
}

/** @brief Write a register to the remote controller (and keep it). */
bool NetDriver::writeRegister(Register reg, int32_t value)
{
    if(!registerWritable(reg))
        return false;
    if(reg == REG_CTRL_ENABLE || reg == REG_RF_ON)
        value = value != 0;
    pva::osal::LockGuard g(*mutex_);
    if(reg != REG_FAULT_RESET)          // a pulse: never cached, always reads 0
        regs_[reg] = value;
    pending_[reg] = true;
    pendingValue_[reg] = value;
    return true;
}

bool NetDriver::latestFrame(Frame& frame)
{
    pva::osal::LockGuard g(*mutex_);
    if(newest_->sequence == 0)
        return false;
    std::memcpy(&frame, newest_, sizeof(Frame));
    taken_ = true;
    return true;
}

/**
 * @brief The connection task: connect, run a session, and after a loss
 *        reconnect, logging the loss once rather than at every attempt.
 */
void NetDriver::run()
{
    bool reported = false;
    while(running_)
    {
        pva::osal::ITcpSocket* socket = pva::osal::createTcpSocket();
        if(socket != 0 && socket->connect(host_.c_str(), port_, kConnectTimeoutMs))
        {
            PVA_LOG(LogLevel::INFO, "LLRF net: connected to %s:%u", host_.c_str(), port_);
            reported = false;
            socket->setReceiveTimeoutSeconds(kReceiveTimeoutS);
            session(*socket);
            PVA_LOG(LogLevel::WARN, "LLRF net: connection to %s:%u lost; reconnecting",
                    host_.c_str(), port_);
        }
        else if(!reported)
        {
            PVA_LOG(LogLevel::WARN, "LLRF net: no controller model at %s:%u; retrying every second",
                    host_.c_str(), port_);
            reported = true;
        }
        if(socket != 0)
        {
            socket->close();
            delete socket;
        }
        if(running_)
            pva::osal::sleepMilliseconds(1000);
    }
}

/**
 * @brief Receive exactly `size` bytes while running.
 *
 * @return false when the connection closed or the driver stops
 */
bool NetDriver::readExact(pva::osal::ITcpSocket& socket, uint8_t* data, std::size_t size)
{
    std::size_t got = 0;
    while(got < size && running_)
    {
        const int n = socket.receive(data + got, size - got);
        if(n <= 0)
            return false;               // closed, failed, or no data for kReceiveTimeoutS
        got += static_cast<std::size_t>(n);
    }
    return got == size;
}

/**
 * @brief Send the setpoints written since the last call; with all, every
 *        writable register (except the fault-reset pulse), as at the start of a
 *        session.
 */
bool NetDriver::sendPendingWrites(pva::osal::ITcpSocket& socket, bool all)
{
    uint8_t msg[kHeaderBytes + 8];
    for(int r = 1; r < REG_COUNT; ++r)
    {
        int32_t value;
        {
            pva::osal::LockGuard g(*mutex_);
            const Register reg = static_cast<Register>(r);
            const bool send = pending_[r] ||
                              (all && registerWritable(reg) && reg != REG_FAULT_RESET);
            if(!send)
                continue;
            value = pending_[r] ? pendingValue_[r] : regs_[r];
            pending_[r] = false;
        }
        std::memcpy(msg, "LLRF", 4);
        msg[4] = static_cast<uint8_t>(kTypeWrite);
        msg[5] = 0;
        msg[6] = msg[7] = 0;
        putU32(msg + 8, 8);
        putU32(msg + 12, static_cast<uint32_t>(r));
        putU32(msg + 16, static_cast<uint32_t>(value));
        if(socket.send(msg, sizeof msg) != static_cast<int>(sizeof msg))
            return false;
    }
    return true;
}

/**
 * @brief One connection: send all setpoints first (the IOC owns them), then for
 *        each FRAME from the model take its read-only registers and samples and
 *        raise the frame "interrupt", as LLRFSimulator does.
 *
 * A frame not yet consumed by DevLLRF counts a buffer overrun.
 */
bool NetDriver::session(pva::osal::ITcpSocket& socket)
{
    /* The IOC owns the setpoints: send all of them first. */
    if(!sendPendingWrites(socket, true))
        return false;

    uint8_t header[kHeaderBytes];
    uint8_t fixed[8 + 4 * REG_COUNT];
    while(running_)
    {
        if(!readExact(socket, header, sizeof header))
            return false;
        if(std::memcmp(header, "LLRF", 4) != 0)
        {
            PVA_LOG(LogLevel::ERROR, "LLRF net: bad message header; dropping the connection");
            return false;
        }
        const uint16_t type = getU16(header + 4);
        const uint32_t length = getU32(header + 8);
        if(type != kTypeFrame || length != kFramePayload)
        {
            PVA_LOG(LogLevel::ERROR, "LLRF net: unexpected message type %u length %u (frame is %u)",
                    static_cast<unsigned>(type), static_cast<unsigned>(length),
                    static_cast<unsigned>(kFramePayload));
            return false;
        }
        if(!readExact(socket, fixed, sizeof fixed) ||
           !readExact(socket, reinterpret_cast<uint8_t*>(rxSamples_),
                      2 * CH_COUNT * kSamples))
            return false;

        const uint64_t sequence = static_cast<uint64_t>(getU32(fixed)) |
                                  (static_cast<uint64_t>(getU32(fixed + 4)) << 32);
        uint64_t irqMicros;
        {
            pva::osal::LockGuard g(*mutex_);
            /* Read-only registers come from the model; setpoints stay the IOC's. */
            for(int r = 1; r < REG_COUNT; ++r)
                if(!registerWritable(static_cast<Register>(r)) && r != REG_BUFFER_OVERRUNS)
                    regs_[r] = static_cast<int32_t>(getU32(fixed + 8 + 4 * r));
            std::memcpy(work_->samples, rxSamples_, sizeof work_->samples);
            work_->sequence = sequence;
            if(!taken_)
                ++regs_[REG_BUFFER_OVERRUNS];      // DevLLRF missed the previous frame
            Frame* published = work_;
            work_ = newest_;
            newest_ = published;
            taken_ = false;
            irqMicros = pva::osal::monotonicMicroseconds();
            newest_->irqMicros = irqMicros;
        }
        /* The frame "interrupt", as LLRFSimulator raises it from its task. */
        if(handler_ != 0)
            handler_(handlerArg_, sequence, irqMicros);

        if(!sendPendingWrites(socket, false))
            return false;
    }
    return true;
}

} // namespace llrf
