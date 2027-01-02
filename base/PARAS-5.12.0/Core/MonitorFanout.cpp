// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file MonitorFanout.cpp
 * @brief MonitorFanout: the IOC has one monitor-event publisher; the fanout
 *        takes that slot (attach) and hands every event (record name, type,
 *        value, sequence number, DBE event mask) to each listener added, in
 *        order.
 *
 * This is how the PVA server and the CA server both receive every record update
 * when an IOC serves both protocols.
 */
#include "MonitorFanout.h"

namespace paras {

bool MonitorFanout::addListener(const Listener& listener)
{
    if(!listener)
        return false;
    listeners_.push_back(listener);
    return true;
}

void MonitorFanout::attach(PARASIOC& ioc)
{
    ioc.setMonitorEventPublisher(
        [this](const std::string& name, const TypeDef& type,
               const PVValue& value, uint64_t sequence, uint16_t eventMask)
        {
            publish(name, type, value, sequence, eventMask);
        });
}

void MonitorFanout::publish(const std::string& name, const TypeDef& type,
                            const PVValue& value, uint64_t sequence,
                            uint16_t eventMask) const
{
    for(std::size_t i = 0; i < listeners_.size(); ++i)
        listeners_[i](name, type, value, sequence, eventMask);
}

} // namespace paras
