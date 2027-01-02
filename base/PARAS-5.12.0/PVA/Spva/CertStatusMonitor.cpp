// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file CertStatusMonitor.cpp
 * @brief Cert-status PV monitors over the PARAS pvAccess client (see the
 *        header).
 */
#include "CertStatusMonitor.h"

#include <vector>

#include <openssl/x509.h>

#include "Client/ParasClient.h"
#include "OSAL/OSALTime.h"
#include "PVALog.h"

namespace paras {
namespace spva {

namespace {
/**
 * @brief How long an unused status monitor is kept (cert-status cache, 7.4).
 */
constexpr uint64_t kIdleKeepMs = 60000;
}

/** @brief One certificate's status PV, shared by every watch of it. */
struct CertStatusMonitor::Entry
{
    std::string pv;
    X509* cert = nullptr;            ///< referenced (X509_up_ref)
    X509* issuer = nullptr;
    X509_STORE* trust = nullptr;     ///< owned by the monitor
    int64_t notAfter = 0;

    pva::osal::IMutex* mutex = nullptr;
    StatusReport report;
    std::map<int, Listener> listeners;
    int nextId = 1;
    uint64_t idleSinceMs = 0;        ///< when the last listener left (0: in use)

    std::shared_ptr<client::Channel> channel;
    std::shared_ptr<client::Subscription> subscription;

    /**
     * @brief Stops the PV monitor and frees the certificates and the mutex.
     */
    ~Entry()
    {
        if(subscription)
            subscription->cancel();
        if(channel)
            channel->close();
        X509_free(cert);
        X509_free(issuer);
        delete mutex;
    }

    /**
     * @brief Install `next`; call the listeners when the class or state changed
     *        (or on the first report).
     *
     * Never called with `mutex` held.
     */
    void publish(const StatusReport& next)
    {
        std::vector<Listener> toCall;
        StatusReport previous;
        {
            pva::osal::LockGuard lock(*mutex);
            previous = report;
            report = next;
            if(previous.received && previous.cls == next.cls && previous.state == next.state)
                return;
            for(std::map<int, Listener>::const_iterator it = listeners.begin(); it != listeners.end(); ++it)
                toCall.push_back(it->second);
        }
        if(next.cls == StatusClass::Good)
            PVA_LOG(LogLevel::INFO, "SPVA: certificate status %s: %s\n", pv.c_str(), next.describe().c_str());
        else
            PVA_LOG(LogLevel::WARN, "SPVA: certificate status %s: %s\n", pv.c_str(), next.describe().c_str());
        for(std::size_t i = 0; i < toCall.size(); ++i)
            toCall[i](next);
    }

    /** @brief One update of the status PV. */
    void onUpdate(const client::Data& data)
    {
        const client::Structure& s = data.structure;
        std::string state = s.value("state").toString();
        if(state.empty())
            state = s.value("value").toString();          // NTEnum choice text
        const std::vector<double> numbers = s.value("ocsp_response").numbers();
        std::vector<uint8_t> der;
        der.reserve(numbers.size());
        for(std::size_t i = 0; i < numbers.size(); ++i)
            der.push_back(static_cast<uint8_t>(static_cast<int>(numbers[i]) & 0xFF));

        const OcspResult ocsp = checkOcsp(der, cert, issuer, trust);
        publish(classify(state, ocsp, CertStatusMonitor::now(), notAfter));
    }
};

CertStatusMonitor::CertStatusMonitor(X509_STORE* trust)
    : trust_(trust),
      mutex_(pva::osal::createMutex()),
      task_(nullptr),
      stopping_(false)
{
    if(trust_ != nullptr)
        X509_STORE_up_ref(trust_);
}

/** @brief Stop and join the freshness task before the entries go. */
CertStatusMonitor::~CertStatusMonitor()
{
    stopping_ = true;
    if(task_ != nullptr)
    {
        task_->join();
        delete task_;
    }
    /* Stop the client first (no more callbacks), then the entries. */
    if(context_)
        context_->close();
    {
        pva::osal::LockGuard lock(*mutex_);
        entries_.clear();
    }
    context_.reset();
    X509_STORE_free(trust_);
    delete mutex_;
}

/** @brief The current time in POSIX seconds (0 when the clock is not set). */
int64_t CertStatusMonitor::now()
{
    pva::osal::TimeStamp t;
    if(pva::osal::getCurrentTime(t))
        return t.secondsPastEpoch;
    return 0;
}

std::size_t CertStatusMonitor::activeMonitors() const
{
    pva::osal::LockGuard lock(*mutex_);
    return entries_.size();
}

/**
 * @brief Watch one certificate's status PV; connections with the same
 *        certificate share one entry.
 *
 * The client context is created on first use from the EPICS_PVA_* environment
 * (EPICS_PVA_ADDR_LIST should name PVACMS where broadcasts do not reach it),
 * over plain pvAccess: the content is trusted by its OCSP signature, not by the
 * transport.
 */
std::shared_ptr<CertStatusMonitor::Watch>
CertStatusMonitor::watch(const std::string& pv, X509* cert, X509* issuer, const Listener& listener)
{
    std::shared_ptr<Entry> entry;
    bool created = false;
    {
        pva::osal::LockGuard lock(*mutex_);
        if(!context_)
        {
            /* The client context (searches, connections) is made on first
             * use, from the EPICS_PVA_* environment: EPICS_PVA_ADDR_LIST
             * should name PVACMS where broadcasts do not reach it. */
            client::Config config = client::Config::fromEnvironment();
            /* Status PVs are read over plain pvAccess (their content is
             * checked by its OCSP signature, not by the transport). A TLS
             * client here would watch PVACMS's own certificate in turn. */
            config.pvaTlsKeychain.clear();
            config.pvaTlsOnly = false;
            context_.reset(new client::Context(config));
            task_ = pva::osal::createTask([this]() { freshnessLoop(); }, "SPVACertStatus", 0,
                                          pva::osal::kPriorityNetworkLow);
            if(task_ != nullptr && !task_->start())
            {
                delete task_;
                task_ = nullptr;
            }
        }
        std::map<std::string, std::shared_ptr<Entry> >::iterator it = entries_.find(pv);
        if(it != entries_.end())
            entry = it->second;
        if(!entry)
        {
            entry = std::make_shared<Entry>();
            entry->pv = pv;
            entry->mutex = pva::osal::createMutex();
            X509_up_ref(cert);
            entry->cert = cert;
            if(issuer != nullptr)
                X509_up_ref(issuer);
            entry->issuer = issuer;
            entry->trust = trust_;
            entry->notAfter = certificateNotAfter(cert);
            entries_[pv] = entry;
            created = true;
        }
    }

    int id;
    {
        pva::osal::LockGuard lock(*entry->mutex);
        id = entry->nextId++;
        entry->listeners[id] = listener;
        entry->idleSinceMs = 0;
    }
    std::shared_ptr<Watch> handle(new Watch(entry, id));

    if(created)
    {
        /* The callback holds a weak reference: the entry is removed (and
         * this monitor cancelled) by freshnessLoop() only. */
        std::weak_ptr<Entry> weak = entry;
        entry->channel = context_->channel("pva://" + pv);
        entry->subscription = entry->channel->monitor(client::kEventValue,
            [weak](const client::Data& data)
            {
                if(std::shared_ptr<Entry> e = weak.lock())
                    e->onUpdate(data);
            });
        PVA_LOG(LogLevel::INFO, "SPVA: watching certificate status %s\n", pv.c_str());
    }
    else
    {
        /* Joined an existing monitor: tell the new listener what is known. */
        const StatusReport current = handle->report();
        if(current.received)
            listener(current);
    }
    return handle;
}

/**
 * @brief Every 100 ms: age each entry's last report (a status can go stale
 *        without any message), tell listeners when the class changes, and drop
 *        entries unused for a minute, here rather than in a client callback.
 */
void CertStatusMonitor::freshnessLoop()
{
    while(!stopping_)
    {
        for(int i = 0; i < 10 && !stopping_; ++i)
            pva::osal::sleepMilliseconds(100);
        if(stopping_)
            break;

        /* Entries unused for a minute are dropped here, on this task: the
         * entry's destructor cancels its client monitor, which must not
         * happen inside a client callback. */
        std::vector<std::shared_ptr<Entry> > live;
        std::vector<std::shared_ptr<Entry> > retired;
        const uint64_t nowMs = pva::osal::monotonicMilliseconds();
        {
            pva::osal::LockGuard lock(*mutex_);
            for(std::map<std::string, std::shared_ptr<Entry> >::iterator it = entries_.begin();
                it != entries_.end();)
            {
                bool idleTooLong = false;
                {
                    pva::osal::LockGuard entryLock(*it->second->mutex);
                    if(it->second->listeners.empty())
                    {
                        if(it->second->idleSinceMs == 0)
                            it->second->idleSinceMs = nowMs;
                        idleTooLong = nowMs - it->second->idleSinceMs > kIdleKeepMs;
                    }
                }
                if(idleTooLong)
                {
                    retired.push_back(it->second);
                    entries_.erase(it++);
                }
                else
                {
                    live.push_back(it->second);
                    ++it;
                }
            }
        }
        for(std::size_t i = 0; i < retired.size(); ++i)
            PVA_LOG(LogLevel::INFO, "SPVA: stopped watching certificate status %s\n",
                    retired[i]->pv.c_str());
        retired.clear();                     // destructors run here, on this task
        const int64_t t = now();
        for(std::size_t i = 0; i < live.size(); ++i)
        {
            StatusReport current;
            {
                pva::osal::LockGuard lock(*live[i]->mutex);
                current = live[i]->report;
            }
            const StatusReport aged = age(current, t, live[i]->notAfter);
            if(aged.cls != current.cls)
                live[i]->publish(aged);
        }
    }
}

/**
 * @brief Stop this watch: its listener is not called again.
 *
 * The PV monitor itself stays a while for the next user.
 */
CertStatusMonitor::Watch::~Watch()
{
    pva::osal::LockGuard lock(*entry_->mutex);
    entry_->listeners.erase(id_);
}

/**
 * @brief The certificate's current status (received false while none has
 *        arrived).
 */
StatusReport CertStatusMonitor::Watch::report() const
{
    pva::osal::LockGuard lock(*entry_->mutex);
    return entry_->report;
}

/** @brief The status PV this watch follows. */
const std::string& CertStatusMonitor::Watch::pv() const
{
    return entry_->pv;
}

} // namespace spva
} // namespace paras
