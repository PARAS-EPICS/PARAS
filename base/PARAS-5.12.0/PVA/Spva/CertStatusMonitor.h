/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file CertStatusMonitor.h
 * @brief Live certificate status for Secure PVA (SPVA spec 7.3, 7.4): a
 *        pvAccess monitor on each certificate's status PV (PVACMS,
 *        CERT:STATUS:...), made with the PARAS client library, shared by every
 *        connection that uses the same certificate.
 *
 *   auto watch = monitor.watch(pv, cert, issuer, [](const StatusReport& r) {
 *       // first update, and every change of class or state
 *   });
 *   watch->report();   // the current status (received == false: none yet)
 *
 * The listener runs on the client library's task or on the monitor's
 * freshness task; it must not block. A watch stops when its handle is
 * destroyed. The PV monitor itself is kept for a minute after its last
 * watch (the cache of spec 7.4: the next connection with the same
 * certificate finds the status already there), then stopped by the
 * monitor's own task, never on a client callback.
 *
 * Every second the reports are re-examined: a GOOD past its freshness limit
 * becomes UNKNOWN (spec 4.7.2), a certificate past notAfter BAD.
 */
#ifndef PARAS_SPVA_CERT_STATUS_MONITOR_H_
#define PARAS_SPVA_CERT_STATUS_MONITOR_H_

#include <functional>
#include <map>
#include <memory>
#include <string>

#include "CertStatus.h"
#include "OSAL/OSALAtomic.h"
#include "OSAL/OSALMutex.h"
#include "OSAL/OSALTask.h"

namespace paras {
namespace client { class Context; }

namespace spva {

/**
 * @brief Follows the status PVs of certificates (PVACMS) for Secure PVA
 *        sessions; see the file description.
 *
 * watch() starts following one certificate and returns a Watch handle; every
 * change of class or state calls the listener. One PV monitor serves every
 * watch of the same certificate.
 */
class CertStatusMonitor
{
public:
    typedef std::function<void(const StatusReport&)> Listener;

    class Watch;
    struct Entry;

    /**
     * @brief `trust`: the trust anchors OCSP responses must chain to
     *        (referenced, not copied; kept alive by the monitor).
     */
    explicit CertStatusMonitor(X509_STORE* trust);
    ~CertStatusMonitor();

    /**
     * @brief Start (or join) the monitor of `pv` for `cert`, issued by
     *        `issuer`.
     *
     * Null if the client context cannot be started.
     */
    std::shared_ptr<Watch> watch(const std::string& pv, X509* cert, X509* issuer,
                                 const Listener& listener);

    /** @brief Number of PV monitors running (for tests and diagnostics). */
    std::size_t activeMonitors() const;

    static int64_t now();

private:
    CertStatusMonitor(const CertStatusMonitor&) = delete;
    CertStatusMonitor& operator=(const CertStatusMonitor&) = delete;

    void freshnessLoop();

    X509_STORE* trust_;
    pva::osal::IMutex* mutex_;
    std::map<std::string, std::shared_ptr<Entry> > entries_;
    std::unique_ptr<client::Context> context_;
    pva::osal::ITask* task_;
    pva::osal::Atomic<bool> stopping_;
};

/**
 * @brief A handle on one certificate's status; destroying it stops its
 *        listener.
 */
class CertStatusMonitor::Watch
{
public:
    ~Watch();
    StatusReport report() const;
    const std::string& pv() const;

private:
    friend class CertStatusMonitor;
    /** @brief Made by CertStatusMonitor::watch() only. */
    Watch(const std::shared_ptr<Entry>& entry, int id) : entry_(entry), id_(id) {}
    std::shared_ptr<Entry> entry_;
    int id_;
};

} // namespace spva
} // namespace paras

#endif /* PARAS_SPVA_CERT_STATUS_MONITOR_H_ */
