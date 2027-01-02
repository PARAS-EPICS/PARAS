// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file IoScan.cpp
 * @brief Typical use in a device support: struct Channel { paras::IoScanList
 *        scanList; ... }; // private data long getIoIntInfo(int, PVRecord&,
 *        void* p, paras::IoScanList*& list) { list =
 *        &static_cast\<Channel*>(p)->scanList; return 0; } in the acquisition
 *        task, when new data is there:
 *        paras::scanIoRequest(&channel->scanList);
 *
 * Implements IoScan.h.
 */
#include "IoScan.h"
#include "OSAL/OSALEvent.h"

namespace paras {

/** @brief An empty list named `name` (for dbior-style reports). */
IoScanList::IoScanList(const std::string& name)
    : name_(name)
{
    /* The atomics start false / null. */
}

/**
 * @brief Mark the list pending for every scan priority and wake those scan
 *        tasks.
 *
 * The pending flag is atomic: a request that comes while the task is busy is
 * not lost, and several requests before the task runs become one processing.
 */
void IoScanList::request()
{
    for(int p = 0; p < kPriorities; ++p)
    {
        pending_[p].store(true);
        pva::osal::IEvent* wakeup = wakeup_[p].load();
        if(wakeup != nullptr)
            wakeup->signal();
    }
}

/**
 * @brief scanIoRequest() from an interrupt handler: mark every priority pending
 *        and wake its task with signalFromIsr().
 *
 * Never blocks, never allocates.
 */
void IoScanList::requestFromIsr()
{
    /* Only lock-free atomic stores and ISR-safe gives (at most one per
     * priority): nothing here may block or allocate. */
    for(int p = 0; p < kPriorities; ++p)
    {
        pending_[p].store(true);
        pva::osal::IEvent* wakeup = wakeup_[p].load();
        if(wakeup != nullptr)
            wakeup->signalFromIsr();
    }
}

/**
 * @brief Called by the I/O Intr scanner of `priority`: the event to signal when
 *        this list is requested.
 */
void IoScanList::attach(pva::osal::IEvent* wakeup, int priority)
{
    if(priority >= 0 && priority < kPriorities)
        wakeup_[priority].store(wakeup);
}

/**
 * @brief exchange(false) reads and clears the flag in one step, so a request
 *        that arrives just after is seen next time.
 */
bool IoScanList::takePending(int priority)
{
    return priority >= 0 && priority < kPriorities && pending_[priority].exchange(false);
}

void scanIoRequest(IoScanList* list)
{
    if(list != nullptr)
        list->request();
}

/**
 * @brief scanIoRequest() from an interrupt handler (see
 *        IoScanList::requestFromIsr()).
 */
void scanIoRequestFromIsr(IoScanList* list)
{
    if(list != nullptr)
        list->requestFromIsr();
}

} // namespace paras
