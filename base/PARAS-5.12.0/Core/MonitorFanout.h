/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_MONITOR_FANOUT_H
#define PARAS_MONITOR_FANOUT_H

/**
 * @file MonitorFanout.h
 * @brief Protocol-neutral monitor fan-out.
 *
 * PARASIOC raises monitor events with EPICS semantics (MDEL/ADEL deadbands,
 * alarm changes; see IOC/MonitorDeadband.h) through a single event-publisher
 * slot (setMonitorEventPublisher). MonitorFanout takes that slot and
 * forwards each event, with its DBE mask, to every protocol listener that
 * registered with it, so several protocol servers can watch the same
 * records without knowing about each other.
 *
 * Listeners are added at startup, before scanning starts and before any
 * client can connect; after that the list is read-only, so publishing needs
 * no lock. Listeners run on the processing thread (often a scan task) and
 * must only queue work, never block.
 *
 * The event publisher covers scan, forward-link and put() processing. The
 * PVA server still uses PARASIOC's older MonitorPublisher (every scan and
 * forward-link processing, no mask) and reports its own puts; moving it here
 * gives PVA the same deadbands.
 *
 * The CA server is the first user. The PVA server still takes the
 * publisher slot directly (see config/paras.config); once it registers here
 * instead, both protocols can be built into one image.
 */

#include "PARASIOC.h"

#include <vector>

namespace paras {

/**
 * @brief Sends every record change to all the protocol servers that want it
 *        (PVA and CA monitors).
 */
class MonitorFanout
{
public:
    typedef PARASIOC::MonitorEventPublisher Listener;

    /**
     * @brief Startup only, before scanning starts.
     *
     * Returns false for an empty listener.
     */
    bool addListener(const Listener& listener);

    /**
     * @brief Take PARASIOC's event-publisher slot.
     *
     * Call once, after adding listeners.
     */
    void attach(PARASIOC& ioc);

    /** @brief Forward one update to every listener (what PARASIOC calls). */
    void publish(const std::string& name, const TypeDef& type,
                 const PVValue& value, uint64_t sequence, uint16_t eventMask) const;

    /** @brief Number of listeners. */
    std::size_t listenerCount() const { return listeners_.size(); }

private:
    std::vector<Listener> listeners_;
};

} // namespace paras

#endif
