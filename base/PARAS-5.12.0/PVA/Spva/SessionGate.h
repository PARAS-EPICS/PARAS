/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file SessionGate.h
 * @brief Certificate-status state of one Secure PVA session, shared between the
 *        session (PVAConnection, which asks whether it may go on) and the
 *        status monitors (which change it from their own tasks):
 *
 *   both certificates GOOD    the session runs
 *   either one UNKNOWN        paused: the socket stays open; requests are
 *                             held and monitor updates wait (spec 8.4,
 *                             15.2), until both are GOOD again
 *   either one BAD            closed: the socket is shut down
 *
 * A certificate without a status PV, or with no_revocation_check, counts as
 * GOOD. Plain header (OSAL only) so PVAConnection can hold it in every build.
 */
#ifndef PARAS_SPVA_SESSION_GATE_H_
#define PARAS_SPVA_SESSION_GATE_H_

#include "OSAL/OSALAtomic.h"
#include "OSAL/OSALMutex.h"
#include "OSAL/OSALSocket.h"

namespace paras {
namespace spva {

class SessionGate
{
public:
    SessionGate()
        : ownGood_(true), peerGood_(true), closed_(false),
          mutex_(pva::osal::createMutex()), socket_(nullptr)
    {
    }
    ~SessionGate() { delete mutex_; }

    /**
     * @brief The session's socket, for close(); detach() when the session ends.
     */
    void attach(pva::osal::ITcpSocket* socket)
    {
        pva::osal::LockGuard lock(*mutex_);
        socket_ = socket;
        if(closed_)
            socket_->shutdown();
    }
    void detach()
    {
        pva::osal::LockGuard lock(*mutex_);
        socket_ = nullptr;
    }

    void setOwnGood(bool good) { ownGood_ = good; }
    void setPeerGood(bool good) { peerGood_ = good; }

    /** @brief BAD: end the session (from any task). */
    void close()
    {
        pva::osal::LockGuard lock(*mutex_);
        closed_ = true;
        if(socket_ != nullptr)
            socket_->shutdown();
    }

    bool paused() const { return !(ownGood_.load() && peerGood_.load()); }
    bool closed() const { return closed_.load(); }

    /** @brief A session is running on it (attach() done, detach() not yet). */
    bool running() const
    {
        pva::osal::LockGuard lock(*mutex_);
        return socket_ != nullptr;
    }

private:
    SessionGate(const SessionGate&) = delete;
    SessionGate& operator=(const SessionGate&) = delete;

    pva::osal::Atomic<bool> ownGood_;
    pva::osal::Atomic<bool> peerGood_;
    pva::osal::Atomic<bool> closed_;
    mutable pva::osal::IMutex* mutex_;
    pva::osal::ITcpSocket* socket_;
};

} // namespace spva
} // namespace paras

#endif /* PARAS_SPVA_SESSION_GATE_H_ */
