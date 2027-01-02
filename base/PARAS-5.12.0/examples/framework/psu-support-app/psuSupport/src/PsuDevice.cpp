// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PsuDevice.cpp
 * @brief PsuDevice implementation (protocol in PsuDevice.h).
 *
 * Each port has one poll task that owns the TCP connection: it reads the
 * readbacks every pollMs, reconnects after an error (and asks *IDN? again), and
 * keeps the latest readback under a lock. Records read that copy and never wait
 * for the network; commands (setpoint, output on/off) are sent on the same
 * connection under the port lock.
 */
#include "PsuDevice.h"

#include <IOC/IoScan.h>
#include <OSALMutex.h>
#include <OSALSocket.h>
#include <OSALTask.h>
#include <PVALog.h>

#include <cmath>
#include <cstdlib>
#include <map>
#include <sstream>

namespace psu {

namespace {
const int kConnectTimeoutMs = 1000;
const int kReplyTimeoutMs = 1000;

/** @brief The ports by name (they live as long as the process). */
std::map<std::string, PsuPort*>& registry()
{
    static std::map<std::string, PsuPort*> ports;   // lives for the process
    return ports;
}
} // namespace

/**
 * @brief A port to host:port polled every `pollMs` (at least 20 ms); not
 *        started yet.
 */
PsuPort::PsuPort(const std::string& name, const std::string& host, uint16_t port, unsigned pollMs)
    : name_(name), host_(host), port_(port), pollMs_(pollMs < 20 ? 20 : pollMs),
      lock_(pva::osal::createMutex()), dataLock_(pva::osal::createMutex()), socket_(0),
      ioScan_(new paras::IoScanList("psu:" + name)), started_(false), polls_(0), errors_(0)
{
}

/** @brief Closes the connection and frees the mutexes. */
PsuPort::~PsuPort()
{
    dropLocked();
    delete lock_;
    delete dataLock_;
}

/** @brief "host:port". */
std::string PsuPort::address() const
{
    std::ostringstream s;
    s << host_ << ":" << port_;
    return s.str();
}

void PsuPort::start()
{
    if(started_)
        return;
    started_ = true;
    pva::osal::ITask* task = pva::osal::createTask([this]() { pollLoop(); }, ("psu-" + name_).c_str(), 16u * 1024u);
    if(task == 0 || !task->startDetached())
        PVA_LOG(LogLevel::ERROR, "psu %s: cannot start the poll task", name_.c_str());
    delete task;
}

Readback PsuPort::readback() const
{
    pva::osal::LockGuard g(*dataLock_);
    return data_;
}

/** @brief Polls done so far. */
unsigned long PsuPort::polls() const { pva::osal::LockGuard g(*dataLock_); return polls_; }
/** @brief Polls that failed. */
unsigned long PsuPort::errors() const { pva::osal::LockGuard g(*dataLock_); return errors_; }

/** @brief Close and delete the socket (the caller holds the lock). */
void PsuPort::dropLocked()
{
    if(socket_ != 0)
    {
        socket_->close();
        delete socket_;
        socket_ = 0;
    }
    pending_.clear();
}

/** @brief Connect if not connected (under the port lock). */
bool PsuPort::ensureConnectedLocked(std::string& error)
{
    if(socket_ != 0)
        return true;
    pva::osal::ITcpSocket* s = pva::osal::createTcpSocket();
    if(s == 0 || !s->connect(host_.c_str(), port_, kConnectTimeoutMs))
    {
        delete s;
        error = "cannot connect to " + address();
        return false;
    }
    socket_ = s;
    pending_.clear();
    return true;
}

/**
 * @brief Send one command line and read its reply line.
 *
 * "ERR ..." is a device error; a closed connection or no reply in time drops
 * the connection.
 */
bool PsuPort::transactLocked(const std::string& cmd, std::string& reply, std::string& error)
{
    if(!ensureConnectedLocked(error))
        return false;
    const std::string line = cmd + "\n";
    if(socket_->send(reinterpret_cast<const uint8_t*>(line.data()), line.size()) != static_cast<int>(line.size()))
    {
        error = "send failed";
        dropLocked();
        return false;
    }
    for(;;)
    {
        const std::size_t nl = pending_.find('\n');
        if(nl != std::string::npos)
        {
            reply = pending_.substr(0, nl);
            pending_.erase(0, nl + 1);
            if(!reply.empty() && reply[reply.size() - 1] == '\r')
                reply.erase(reply.size() - 1);
            if(reply.compare(0, 4, "ERR ") == 0 || reply == "ERR")
            {
                error = "device: " + reply;
                return false;
            }
            return true;
        }
        uint8_t buf[256];
        const int n = socket_->receiveFor(buf, sizeof(buf), kReplyTimeoutMs);
        if(n <= 0)
        {
            error = n == 0 ? "connection closed" : "no reply (timeout)";
            dropLocked();
            return false;
        }
        pending_.append(reinterpret_cast<const char*>(buf), static_cast<std::size_t>(n));
    }
}

bool PsuPort::command(const std::string& cmd, std::string& reply, std::string& error)
{
    pva::osal::LockGuard g(*lock_);
    const bool ok = transactLocked(cmd, reply, error);
    if(!ok)
    {
        pva::osal::LockGuard d(*dataLock_);
        ++errors_;
    }
    return ok;
}

namespace {
/**
 * @brief A number at the start of `text`.
 *
 * @return false when there is none
 */
bool number(const std::string& text, double& out)
{
    char* end = 0;
    out = std::strtod(text.c_str(), &end);
    return end != text.c_str();
}
} // namespace

/**
 * @brief The poll task: *IDN? once per connection, then the readbacks
 *        (MEAS:CURR?, MEAS:VOLT?, OUTP?, CURR?) every pollMs; each round
 *        triggers the I/O Intr records.
 */
void PsuPort::pollLoop()
{
    bool identRead = false;
    for(;;)
    {
        Readback r;
        std::string reply, error;
        bool ok = true;
        {
            pva::osal::LockGuard g(*lock_);
            if(!identRead && transactLocked("*IDN?", reply, error))
            {
                r.ident = reply;
                identRead = true;
            }
            ok = ok && transactLocked("MEAS:CURR?", reply, error) && number(reply, r.current);
            ok = ok && transactLocked("MEAS:VOLT?", reply, error) && number(reply, r.voltage);
            double out = 0;
            ok = ok && transactLocked("OUTP?", reply, error) && number(reply, out);
            r.output = out != 0 ? 1 : 0;
            ok = ok && transactLocked("CURR?", reply, error) && number(reply, r.setpoint);
            if(!ok)
                identRead = false;   // read it again after a reconnect
        }
        r.connected = ok;

        bool changed;
        {
            pva::osal::LockGuard d(*dataLock_);
            if(r.ident.empty())
                r.ident = data_.ident;
            changed = r.connected != data_.connected || r.output != data_.output ||
                      std::fabs(r.current - data_.current) > 1e-9 || std::fabs(r.voltage - data_.voltage) > 1e-9 ||
                      std::fabs(r.setpoint - data_.setpoint) > 1e-9 || r.ident != data_.ident;
            if(!ok && data_.connected)
                PVA_LOG(LogLevel::WARN, "psu %s (%s): %s", name_.c_str(), address().c_str(), error.c_str());
            data_ = r;
            ++polls_;
            if(!ok)
                ++errors_;
        }
        if(changed)
            paras::scanIoRequest(ioScan_);   // processes the I/O Intr records
        pva::osal::sleepMilliseconds(ok ? pollMs_ : 1000);
    }
}

bool configurePort(const std::string& name, const std::string& host, uint16_t port, unsigned pollMs)
{
    if(name.empty() || host.empty() || port == 0 || registry().count(name) != 0)
        return false;
    registry()[name] = new PsuPort(name, host, port, pollMs);
    return true;
}

/** @brief The port `name`, or null. */
PsuPort* findPort(const std::string& name)
{
    std::map<std::string, PsuPort*>::const_iterator it = registry().find(name);
    return it == registry().end() ? 0 : it->second;
}

/** @brief Every port. */
std::vector<PsuPort*> allPorts()
{
    std::vector<PsuPort*> out;
    for(std::map<std::string, PsuPort*>::const_iterator it = registry().begin(); it != registry().end(); ++it)
        out.push_back(it->second);
    return out;
}

/**
 * @brief psuIoc --port NAME=host:port[,pollMs]: one port from the command line.
 */
bool configurePortSpec(const std::string& spec, std::string& error)
{
    const std::size_t eq = spec.find('=');
    const std::size_t colon = spec.rfind(':');
    if(eq == std::string::npos || colon == std::string::npos || colon < eq)
    {
        error = "expected NAME=host:port[,pollMs], got '" + spec + "'";
        return false;
    }
    const std::string name = spec.substr(0, eq);
    const std::string host = spec.substr(eq + 1, colon - eq - 1);
    std::string rest = spec.substr(colon + 1);
    unsigned pollMs = 200;
    const std::size_t comma = rest.find(',');
    if(comma != std::string::npos)
    {
        pollMs = static_cast<unsigned>(std::atoi(rest.c_str() + comma + 1));
        rest.erase(comma);
    }
    const int port = std::atoi(rest.c_str());
    if(port <= 0 || port > 65535 || !configurePort(name, host, static_cast<uint16_t>(port), pollMs))
    {
        error = "bad or duplicate port '" + spec + "'";
        return false;
    }
    return true;
}

} // namespace psu
