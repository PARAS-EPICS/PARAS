/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PSU_DEVICE_H
#define PSU_DEVICE_H
/**
 * @file PsuDevice.h
 * @brief psuSupport: driver for a TCP power supply with an ASCII (SCPI-like)
 *        protocol, one line per command, "\\n" terminated:
 *
 *   *IDN?            -> identification
 *   CURR \<A>         -> OK        set the current setpoint
 *   CURR?            -> \<A>       setpoint
 *   MEAS:CURR?       -> \<A>       measured current
 *   MEAS:VOLT?       -> \<V>       measured voltage
 *   OUTP 0|1         -> OK        output off / on
 *   OUTP?            -> 0|1
 *   (errors: ERR \<text>)
 *
 * One PsuPort per supply: a connection plus a poll task that reads the
 * readbacks every pollMs and wakes the I/O Intr records when they change.
 * Uses only the PARAS OSAL (sockets, tasks, mutexes), so the module runs on
 * every PARAS target, not only Linux.
 *
 * Public API for the IOC application (before Ioc::start()):
 *   psu::configurePort("PS1", "192.168.1.50", 5025, 200);
 */
#include <cstdint>
#include <string>
#include <vector>

namespace paras { class IoScanList; }
namespace pva { namespace osal { class IMutex; class ITcpSocket; } }

namespace psu {

/**
 * @brief What one poll read from the supply: connected, current, voltage,
 *        output state and identity.
 */
struct Readback
{
    bool connected = false;
    double current = 0;
    double voltage = 0;
    int output = 0;
    double setpoint = 0;
    std::string ident;
};

/**
 * @brief One power supply on TCP (a SCPI-like text protocol): a task polls it
 *        and keeps the latest readback; records read the readback and send
 *        setpoints.
 */
class PsuPort
{
public:
    PsuPort(const std::string& name, const std::string& host, uint16_t port, unsigned pollMs);
    ~PsuPort();

    const std::string& name() const { return name_; }
    std::string address() const;

    /**
     * @brief Start the poll task (once; called by the device support at init).
     */
    void start();

    /** @brief Latest readbacks (a copy, safe from any task). */
    Readback readback() const;

    /**
     * @brief Send a command and wait for its reply ("OK", a value or "ERR
     *        ..."). false with `error` set on no connection, timeout or ERR.
     */
    bool command(const std::string& cmd, std::string& reply, std::string& error);

    /** @brief Records with SCAN "I/O Intr" are on this list. */
    paras::IoScanList* ioScanList() const { return ioScan_; }

    unsigned long polls() const;
    unsigned long errors() const;

private:
    bool ensureConnectedLocked(std::string& error);
    bool transactLocked(const std::string& cmd, std::string& reply, std::string& error);
    void dropLocked();
    void pollLoop();

    std::string name_, host_;
    uint16_t port_;
    unsigned pollMs_;
    pva::osal::IMutex* lock_;      ///< serializes the connection
    pva::osal::IMutex* dataLock_;  ///< protects data_
    pva::osal::ITcpSocket* socket_;
    std::string pending_;          ///< received bytes not yet a full line
    Readback data_;
    paras::IoScanList* ioScan_;
    bool started_;
    unsigned long polls_, errors_;
};

/** @brief Port registry. */
bool configurePort(const std::string& name, const std::string& host, uint16_t port, unsigned pollMs = 200);
PsuPort* findPort(const std::string& name);
std::vector<PsuPort*> allPorts();

/** @brief "PS1=127.0.0.1:9101[,pollMs]" -> configurePort(). */
bool configurePortSpec(const std::string& spec, std::string& error);

} // namespace psu

#endif // PSU_DEVICE_H
