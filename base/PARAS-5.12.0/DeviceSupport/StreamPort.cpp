// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file StreamPort.cpp
 * @brief StreamDevice ports over the OSAL: see StreamPort.h.
 *
 * Threads that use a port:
 *  - record processing (scan tasks, puts): take the port, run one protocol
 *    (ensureConnected, flushInput, write, read ...), release it;
 *  - the port's listener task, only if a record has SCAN "I/O Intr": it
 *    takes the port between protocols to wait briefly for unsolicited input,
 *    and steps aside whenever a record is waiting (waiting_).
 * The socket and the read-ahead buffer belong to whoever owns the port;
 * mutex_ covers the rest (ownership, statistics, listeners).
 */
#include "StreamPort.h"

#include "StreamProtocol.h"   // printable()
#include "OSALTask.h"
#include "OSALTime.h"
#include "../PVA/PVALog.h"

#include <cctype>
#include <cstdlib>
#include <map>

namespace paras {
namespace stream {

using pva::osal::LockGuard;

namespace {

/**
 * @brief All ports, by address: two records naming the same device share it.
 */
struct Registry
{
    pva::osal::IMutex* mutex = pva::osal::createMutex();
    std::map<std::string, Port*> ports;
};

/** @brief The ports by name and address (never destroyed). */
Registry& registry()
{
    static Registry r;
    return r;
}

/**
 * @brief PARAS_STREAM_PORT_\<NAME>, the name upper-cased, other characters as
 *        '_'.
 */
std::string envName(const std::string& name)
{
    std::string e = "PARAS_STREAM_PORT_";
    for(char c : name)
        e += std::isalnum(static_cast<unsigned char>(c)) ? static_cast<char>(std::toupper(c)) : '_';
    return e;
}

const int kMinBackoffMs = 1000;
const int kMaxBackoffMs = 5000;

} // namespace

/* ---- Creating and finding ports --------------------------------------- */

bool Port::parseAddress(const std::string& spec, std::string& host, int& port, std::string& error)
{
    std::string s = spec;
    if(s.compare(0, 6, "tcp://") == 0)
        s = s.substr(6);
    if(s.compare(0, 7, "serial:") == 0)
    {
        error = "serial ports are not opened by PARAS: connect the device through a terminal "
                "server and give its host:port";
        return false;
    }
    const std::size_t colon = s.rfind(':');
    if(colon == std::string::npos || colon == 0)
    {
        error = "an address needs host:port, not '" + spec + "'";
        return false;
    }
    char* end = 0;
    const long p = std::strtol(s.c_str() + colon + 1, &end, 10);
    if(*end != '\0' || p <= 0 || p > 65535)
    {
        error = "bad TCP port in '" + spec + "'";
        return false;
    }
    host = s.substr(0, colon);
    port = static_cast<int>(p);
    return true;
}

/**
 * @brief The port of a link: a name defined with streamPort (no ':'), or a
 *        host:port address.
 *
 * One Port per name or address, shared by its records.
 */
Port* Port::get(const std::string& spec, std::string& error)
{
    /* A name has no ':' (an address always has one). */
    std::string address = spec;
    if(spec.find(':') == std::string::npos)
    {
        const char* env = std::getenv(envName(spec).c_str());
        if(env == 0 || *env == '\0')
        {
            error = "port '" + spec + "' is not defined: set " + envName(spec) +
                    " (e.g. 10.0.0.5:4001), or give the address in the link";
            return 0;
        }
        address = env;
    }
    std::string host;
    int tcpPort = 0;
    if(!parseAddress(address, host, tcpPort, error))
    {
        error = "port '" + spec + "': " + error;
        return 0;
    }
    Registry& r = registry();
    LockGuard g(*r.mutex);
    std::map<std::string, Port*>::iterator it = r.ports.find(address);
    if(it != r.ports.end())
        return it->second;
    Port* p = new Port(spec, address, host, tcpPort);
    r.ports[address] = p;
    return p;
}

/** @brief Counters of every port, for the stream report. */
std::vector<PortStats> Port::allStats()
{
    std::vector<PortStats> out;
    Registry& r = registry();
    LockGuard g(*r.mutex);
    for(std::map<std::string, Port*>::iterator it = r.ports.begin(); it != r.ports.end(); ++it)
    {
        Port& p = *it->second;
        LockGuard s(*p.mutex_);
        PortStats st = p.stats_;
        st.name = p.name_;
        st.address = p.address_;
        st.connected = p.connected_;
        out.push_back(st);
    }
    return out;
}

/** @brief A port `name` for `address` (host:port), not connected yet. */
Port::Port(const std::string& name, const std::string& address, const std::string& host, int tcpPort)
    : name_(name), address_(address), host_(host), tcpPort_(tcpPort), owner_(pva::osal::createMutex()),
      mutex_(pva::osal::createMutex())
{
}

/* ---- Ownership ---------------------------------------------------------- */

/**
 * @brief The OSAL mutex has no timed lock, so take() tries the owner mutex once
 *        per millisecond (one tick on an RTOS) until timeoutMs. waiting_ tells
 *        the listener that a record wants the port.
 */
bool Port::take(int timeoutMs)
{
    const uint64_t deadline = pva::osal::monotonicMilliseconds() + static_cast<uint64_t>(timeoutMs > 0 ? timeoutMs : 0);
    {
        LockGuard g(*mutex_);
        ++waiting_;
    }
    bool owned;
    while(!(owned = owner_->tryLock()) && pva::osal::monotonicMilliseconds() < deadline)
        pva::osal::sleepMilliseconds(1);
    LockGuard g(*mutex_);
    --waiting_;
    return owned;
}

/** @brief Give the port back after take(). */
void Port::release()
{
    owner_->unlock();
}

/* ---- State and statistics ------------------------------------------- */

/** @brief True while the TCP connection is up. */
bool Port::connected() const
{
    LockGuard g(*mutex_);
    return connected_;
}

/** @brief Add one to a statistics counter. */
void Port::count(uint64_t PortStats::*counter)
{
    LockGuard g(*mutex_);
    ++(stats_.*counter);
}

/** @brief Count an input that did not match its protocol. */
void Port::countMismatch()
{
    count(&PortStats::mismatches);
}

/** @brief Remember the last error, for reports. */
void Port::noteError(const std::string& error)
{
    LockGuard g(*mutex_);
    stats_.lastError = error;
}

/* ---- Connection (owner only) ------------------------------------------ */

bool Port::ensureConnected(int timeoutMs, std::string& error)
{
    if(socket_ != 0)
        return true;
    const uint64_t now = pva::osal::monotonicMilliseconds();
    {
        LockGuard g(*mutex_);
        if(now < retryAtMs_)
        {
            /* Still backing off: fail at once with the reason from the last try. */
            error = "not connected (" + (stats_.lastError.empty() ? std::string("retrying") : stats_.lastError) + ")";
            return false;
        }
    }
    pva::osal::ITcpSocket* s = pva::osal::createTcpSocket();
    if(s == 0 || !s->connect(host_.c_str(), static_cast<uint16_t>(tcpPort_), timeoutMs > 0 ? timeoutMs : 1000))
    {
        delete s;
        error = "cannot connect to " + address_;
        LockGuard g(*mutex_);
        retryAtMs_ = now + static_cast<uint64_t>(backoffMs_);
        backoffMs_ = backoffMs_ * 2 < kMaxBackoffMs ? backoffMs_ * 2 : kMaxBackoffMs;
        stats_.lastError = error;
        return false;
    }
    s->setSendTimeoutMilliseconds(1000);
    socket_ = s;
    pending_.clear();
    {
        LockGuard g(*mutex_);
        connected_ = true;
        backoffMs_ = kMinBackoffMs;
        ++stats_.connects;
        stats_.lastError.clear();
    }
    PVA_LOG(LogLevel::INFO, "stream port %s: connected to %s", name_.c_str(), address_.c_str());
    return true;
}

/** @brief Close and delete the socket. */
void Port::closeSocket()
{
    if(socket_ != 0)
    {
        socket_->close();
        delete socket_;
        socket_ = 0;
    }
    pending_.clear();
    LockGuard g(*mutex_);
    connected_ = false;
}

/** @brief Close the connection (the protocol command disconnect). */
void Port::disconnect()
{
    closeSocket();
}

/* ---- Reading and writing (owner only) -------------------------------- */

void Port::flushInput()
{
    pending_.clear();
    if(socket_ == 0)
        return;
    uint8_t buf[256];
    int n;
    while((n = socket_->receiveFor(buf, sizeof buf, 0)) > 0)
    {
    }
    if(n < 0)
        closeSocket();   // closed meanwhile: the write that follows reports it
}

/** @brief Send a whole message within timeoutMs. */
bool Port::write(const std::string& bytes, int timeoutMs, std::string& error)
{
    if(socket_ == 0)
    {
        error = "not connected";
        return false;
    }
    socket_->setSendTimeoutMilliseconds(timeoutMs > 0 ? timeoutMs : 100);
    std::size_t done = 0;
    while(done < bytes.size())
    {
        const int n = socket_->send(reinterpret_cast<const uint8_t*>(bytes.data()) + done, bytes.size() - done);
        if(n <= 0)
        {
            error = "write failed or timed out";
            closeSocket();
            return false;
        }
        done += static_cast<std::size_t>(n);
    }
    count(&PortStats::writes);
    return true;
}

/**
 * @brief Read one message: wait up to firstMs for its start, then up to nextMs
 *        between bytes.
 *
 * It ends at the terminator or, without one, at a pause. Bytes after it are
 * kept for the next read.
 */
Port::ReadResult Port::read(const std::string& terminator, int firstMs, int nextMs, int maxInput,
                            std::string& message, std::string& error)
{
    message.clear();
    if(socket_ == 0)
    {
        error = "not connected";
        return Closed;
    }
    /* Start from what the previous read left over. */
    std::string buf;
    buf.swap(pending_);
    bool any = !buf.empty();
    uint64_t deadline = pva::osal::monotonicMilliseconds() + static_cast<uint64_t>(any ? nextMs : firstMs);

    for(;;)
    {
        /* Is there a whole message yet? */
        if(!terminator.empty())
        {
            const std::size_t t = buf.find(terminator);
            if(t != std::string::npos)
            {
                message = buf.substr(0, t);
                pending_ = buf.substr(t + terminator.size());
                count(&PortStats::reads);
                return Message;
            }
        }
        if(maxInput > 0 && buf.size() >= static_cast<std::size_t>(maxInput))
        {
            message = buf.substr(0, static_cast<std::size_t>(maxInput));
            pending_ = buf.substr(static_cast<std::size_t>(maxInput));
            count(&PortStats::reads);
            return Message;
        }

        /* Out of time? */
        const uint64_t now = pva::osal::monotonicMilliseconds();
        if(now >= deadline)
        {
            if(!any)
            {
                count(&PortStats::timeouts);
                return NoReply;
            }
            message = buf;
            if(terminator.empty())
            {
                /* Without a terminator, a pause ends the message. */
                count(&PortStats::reads);
                return Message;
            }
            error = "no terminator after '" + printable(buf) + "'";
            count(&PortStats::timeouts);
            return Timeout;
        }

        /* Wait for more, at most until the deadline. */
        uint8_t chunk[256];
        const int n = socket_->receiveFor(chunk, sizeof chunk, static_cast<int>(deadline - now));
        if(n < 0)
        {
            error = "connection closed by the device";
            closeSocket();
            noteError(error);
            return Closed;
        }
        if(n > 0)
        {
            buf.append(reinterpret_cast<const char*>(chunk), static_cast<std::size_t>(n));
            any = true;
            deadline = pva::osal::monotonicMilliseconds() + static_cast<uint64_t>(nextMs);
        }
    }
}

/* ---- Worker task ------------------------------------------------------ */

bool Port::submit(const std::function<void()>& job)
{
    pva::osal::IWorkQueue* q;
    {
        LockGuard g(*mutex_);
        if(queue_ == 0)
        {
            q = pva::osal::createWorkQueue(1, kQueueCapacity, "PARASStreamPort", 0, pva::osal::kPriorityDevice);
            if(q == 0 || !q->start())
            {
                delete q;
                stats_.lastError = "cannot start the port's worker task";
                return false;
            }
            queue_ = q;   // lives as long as the port (the IOC)
        }
        q = queue_;
    }
    return q->submit(job);
}

/* ---- I/O Intr --------------------------------------------------------- */

/**
 * @brief Call `onMessage` with every message that arrives while nobody is
 *        reading (I/O Intr records); starts the port's listener task on first
 *        use.
 */
void Port::subscribe(const Listener& onMessage, const std::string& terminator, int pollMs)
{
    bool start;
    {
        LockGuard g(*mutex_);
        listeners_.push_back(onMessage);
        listenTerminator_ = terminator;
        /* The shortest poll asked for, kept within 10..100 ms. */
        const int asked = pollMs > 0 ? pollMs : 100;
        listenPollMs_ = asked < listenPollMs_ ? (asked < 10 ? 10 : asked) : listenPollMs_;
        start = !listening_;
        listening_ = true;
    }
    if(start)
    {
        pva::osal::ITask* task = pva::osal::createTask([this]() { listenLoop(); }, "PARASStreamListen", 0, pva::osal::kPriorityDevice);
        if(task == 0 || !task->startDetached())
            PVA_LOG(LogLevel::ERROR, "stream port %s: cannot start the I/O Intr listener", name_.c_str());
    }
}

/**
 * @brief The listener task: whenever no record wants the port, own it for up to
 *        one poll period and hand any message that arrives to the subscribers.
 *
 * Silence here is normal, so it is not counted as a timeout.
 */
void Port::listenLoop()
{
    for(;;)
    {
        int pollMs;
        std::string terminator;
        bool recordWaiting;
        {
            LockGuard g(*mutex_);
            pollMs = listenPollMs_;
            terminator = listenTerminator_;
            recordWaiting = waiting_ > 0;
        }
        if(recordWaiting)
        {
            pva::osal::sleepMilliseconds(2);   // records first
            continue;
        }

        std::string message, error;
        ReadResult r = NoReply;
        {
            PortOwner owner(*this, pollMs);
            if(!owner.owned())
                continue;
            if(!ensureConnected(1000, error))
            {
                /* Released before sleeping, so records are not held up. */
                r = Closed;
            }
            else
            {
                r = read(terminator, pollMs, pollMs, 0, message, error);
                if(r == NoReply)
                {
                    LockGuard g(*mutex_);
                    --stats_.timeouts;   // read() counted it
                }
            }
        }

        if(r == Closed)
            pva::osal::sleepMilliseconds(static_cast<unsigned int>(pollMs));
        else if(r == Message)
        {
            std::vector<Listener> listeners;
            {
                LockGuard g(*mutex_);
                ++stats_.unsolicited;
                listeners = listeners_;
            }
            for(std::size_t i = 0; i < listeners.size(); ++i)
                listeners[i](message);
        }
        pva::osal::sleepMilliseconds(1);   // a gap for records to take the port
    }
}

} // namespace stream
} // namespace paras
