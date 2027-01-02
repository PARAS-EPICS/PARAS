/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_STREAM_PORT_H
#define PARAS_STREAM_PORT_H
/**
 * @file StreamPort.h
 * @brief StreamDevice ports: the TCP connection to one device, shared by every
 *        record that names it (the role of an asyn IP port in EPICS).
 *
 * A record's link names the port, or gives the address itself:
 *
 *   PS1               a name; the address is in PARAS_STREAM_PORT_PS1
 *   10.0.0.5:4001     the device, or a terminal server for a serial device
 *   tcp://10.0.0.5:4001
 *
 * Serial devices are reached through a terminal server (Moxa NPort and the
 * like); PARAS opens no serial lines itself.
 *
 * One protocol at a time: a record takes the port (take/release, through
 * PortOwner) for the whole of its protocol, so its "out" and "in" are never
 * interleaved with another record's.
 *
 * The connection opens on first use. After a failure it is retried no more
 * often than every 1 s, backing off to 5 s, so records on a dead device fail
 * at once instead of each waiting for a connect timeout.
 *
 * Records scanned periodically run their protocols on the port's own
 * worker task (submit), so a slow or silent device holds up only the
 * records on its port, never the IOC's scan task. One worker per port: a
 * port carries one conversation at a time anyway.
 *
 * Everything system-specific goes through the OSAL (sockets, mutex, task,
 * clock), so the same code runs on Linux, FreeRTOS, uC/OS-III and RTEMS.
 */
#include "OSALMutex.h"
#include "OSALSocket.h"
#include "OSALWorkQueue.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace paras {
namespace stream {

/** @brief What "dbior stream" shows for one port. */
struct PortStats
{
    std::string name, address;
    bool connected = false;
    uint64_t writes = 0, reads = 0, timeouts = 0, mismatches = 0, connects = 0, unsolicited = 0;
    std::string lastError;
};

/**
 * @brief One TCP connection to a message-based device (or terminal server
 *        port), shared by every record on it; a record takes it for the whole
 *        protocol.
 */
class Port
{
public:
    /**
     * @brief The port for a link's port field (a name or an address).
     *
     * Ports are created once and live as long as the IOC. Null, with `error`,
     * when a name is not defined or the address is malformed.
     */
    static Port* get(const std::string& spec, std::string& error);

    /** @brief Split "host:port" or "tcp://host:port". */
    static bool parseAddress(const std::string& spec, std::string& host, int& port, std::string& error);

    static std::vector<PortStats> allStats();

    /** @brief The port's name (PARAS_STREAM_PORT_\<NAME>, or the address). */
    const std::string& name() const { return name_; }
    /** @brief "host:port". */
    const std::string& address() const { return address_; }

    /**
     * @brief Port ownership. take() waits up to timeoutMs; false if another
     *        record still has the port then.
     */
    bool take(int timeoutMs);
    void release();

    /* --- Only while owning the port: ------------------------------------ */

    /**
     * @brief Connect if needed (respecting the back-off).
     *
     * False with `error`.
     */
    bool ensureConnected(int timeoutMs, std::string& error);
    void disconnect();
    /** @brief Drop input that arrived before this protocol's first "out". */
    void flushInput();
    bool write(const std::string& bytes, int timeoutMs, std::string& error);

    /** @brief What readMessage() got. */
    enum ReadResult
    {
        Message,    ///< a complete message (terminator removed)
        NoReply,    ///< nothing arrived within firstMs
        Timeout,    ///< part of a message, then silence for nextMs
        Closed      ///< the connection was lost
    };
    /**
     * @brief Read one message: up to `terminator`, or `maxInput` bytes, or
     *        (with no terminator) until the input pauses for nextMs. firstMs is
     *        the wait for the first byte (ReplyTimeout), nextMs between bytes
     *        (ReadTimeout).
     */
    ReadResult read(const std::string& terminator, int firstMs, int nextMs, int maxInput,
                    std::string& message, std::string& error);

    /* --- Any time: --------------------------------------------------------- */

    bool connected() const;
    void countMismatch();
    void noteError(const std::string& error);

    /**
     * @brief Run `job` on the port's worker task (created on first use).
     *
     * False if the worker cannot be started or kQueueCapacity jobs are waiting.
     */
    bool submit(const std::function<void()>& job);
    static const std::size_t kQueueCapacity = 64;

    /**
     * @brief I/O Intr: `onMessage` receives each message that arrives while no
     *        protocol owns the port (unsolicited input).
     *
     * The first subscriber starts the port's listener task.
     */
    typedef std::function<void(const std::string&)> Listener;
    void subscribe(const Listener& onMessage, const std::string& terminator, int pollMs);

private:
    Port(const std::string& name, const std::string& address, const std::string& host, int tcpPort);
    void closeSocket();
    void listenLoop();
    void count(uint64_t PortStats::*counter);

    const std::string name_, address_, host_;
    const int tcpPort_;

    /**
     * @brief Held by whoever owns the port (a record's protocol, or the
     *        listener).
     *
     * An OSAL mutex, so an RTOS applies priority inheritance to the owner.
     */
    pva::osal::IMutex* owner_;

    /**
     * @brief mutex_ guards everything below except socket_ and pending_, which
     *        only the port's owner touches.
     */
    pva::osal::IMutex* mutex_;
    int waiting_ = 0;              ///< records waiting in take(): the listener yields to them
    bool connected_ = false;
    uint64_t retryAtMs_ = 0;       ///< no reconnect before this (back-off)
    int backoffMs_ = 1000;
    PortStats stats_;
    std::vector<Listener> listeners_;
    std::string listenTerminator_;
    int listenPollMs_ = 100;
    bool listening_ = false;
    pva::osal::IWorkQueue* queue_ = 0;   ///< the port's worker (submit)

    pva::osal::ITcpSocket* socket_ = 0;
    std::string pending_;          ///< bytes read past the last message, kept for the next read
};

/** @brief Owns the port for one scope (one protocol run). */
class PortOwner
{
public:
    /** @brief Take `port`, waiting at most `timeoutMs` (LockTimeout). */
    PortOwner(Port& port, int timeoutMs) : port_(port), owned_(port.take(timeoutMs)) {}
    /** @brief Give the port back if it was taken. */
    ~PortOwner() { if(owned_) port_.release(); }
    /** @brief True when the port was taken. */
    bool owned() const { return owned_; }
private:
    PortOwner(const PortOwner&);
    PortOwner& operator=(const PortOwner&);
    Port& port_;
    bool owned_;
};

} // namespace stream
} // namespace paras

#endif
