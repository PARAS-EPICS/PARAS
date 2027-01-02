/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PSEQ_CLIENT_BACKEND_H
#define PSEQ_CLIENT_BACKEND_H

/**
 * @file SeqClientBackend.h
 * @brief The engine's PV access through the PARAS client
 *        (Client/ParasClient.h): pvAccess, Secure PVA and Channel Access, as
 *        the client is configured by the EPICS_PVA_*, EPICS_PVA_TLS_* and
 *        EPICS_CA_* environment variables.
 *
 * Protocol of a PV: its "pva://" or "ca://" prefix; without one, PSEQ_PROVIDER
 * ("pva" or "ca"; default "pva": the sequencer is a pvAccess application).
 *
 * "field" of a PV: with pvAccess a path in the PV's structure
 * ("alarm.severity", "display.limitHigh", "value.index"); with Channel Access
 * a record field, reached as the channel "NAME.FIELD" ("HIHI", "SEVR").
 *
 * Every machine has its own backend; all share one client context. Callbacks
 * arrive on the client's tasks and go straight to the machine's inbox
 * (IPvSink is thread-safe); after close() none reaches the machine.
 */

#include "SeqEngine.h"

#include <memory>
#include <string>
#include <vector>

namespace paras { namespace client { class Context; class Channel; class Subscription; struct Data; } }

namespace pseq {

/** @brief The client context of the application (created at first use). */
paras::client::Context& clientContext();
/** @brief "pva" or "ca": PSEQ_PROVIDER, default "pva". */
std::string defaultProvider();

/**
 * @brief The engine (SeqEngine.h) only knows the IPvBackend interface.
 *
 * This class implements it with the PARAS client library: open() connects a
 * channel per PV and subscribes to the monitored ones; put()/get() start
 * operations whose results come back later through the IPvSink, tagged with
 * `token` so the engine can tell which operation finished.
 */
class ClientBackend : public IPvBackend
{
public:
    ClientBackend();
    ~ClientBackend();

    bool open(const Definition& def, unsigned defaultQueue, IPvSink& sink, std::string& error) override;
    bool put(int pv, double value, bool wait, uint64_t token) override;
    bool putString(int pv, const std::string& value, bool wait, uint64_t token) override;
    bool get(int pv, uint64_t token) override;
    void close() override;

    /** @brief For seqShow: "pva M1R1:LLRF:RUN" per PV, with its connection. */
    std::vector<std::string> describe() const;

    /**
     * @brief The client calls back on its own tasks, possibly after close() (a
     *        reply already on the way).
     *
     * Shared holds the sink pointer under a lock; close() clears it, and
     * callbacks that find it cleared are dropped.
     */
    struct Shared;     ///< the sink, guarded: late callbacks after close() are dropped

private:
    /**
     * @brief One PV of the machine: the channel name, the structure field, the
     *        protocol and the client objects.
     */
    struct Pv
    {
        std::string channelName;     // as given to the client (with its prefix)
        std::string field;           // pvAccess structure path ("" = value)
        bool pva;
        std::shared_ptr<paras::client::Channel> channel;
        std::shared_ptr<paras::client::Subscription> subscription;
        /** @brief pvAccess by default. */
        Pv() : pva(true) {}
    };
    std::vector<Pv> pvs_;
    std::shared_ptr<Shared> shared_;

    bool sendPut(int pv, bool isString, double number, const std::string& text, bool wait, uint64_t token);
};

/**
 * @brief A client reading as the engine sees it: the value (or the pvAccess
 *        field `field`), its alarm severity, numbers and text.
 */
PvData toPvData(const paras::client::Data& d, const std::string& field);

/**
 * @brief "pva://X" / "ca://X" / "X" -> protocol and the name for the client;
 *        with a Channel Access field, ".FIELD" is added to the name.
 */
void resolvePv(const PvSpec& spec, std::string& channelName, std::string& field, bool& pva);

} // namespace pseq

#endif
