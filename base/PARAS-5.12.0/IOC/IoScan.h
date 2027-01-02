/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file IoScan.h
 * @brief Typical use in a device support: struct Channel { paras::IoScanList
 *        scanList; ... }; // private data long getIoIntInfo(int, PVRecord&,
 *        void* p, paras::IoScanList*& list) { list =
 *        &static_cast\<Channel*>(p)->scanList; return 0; } in the acquisition
 *        task, when new data is there:
 *        paras::scanIoRequest(&channel->scanList);
 */
#ifndef PARAS_IO_SCAN_H
#define PARAS_IO_SCAN_H

#include "OSALAtomic.h"
#include <string>

namespace pva { namespace osal { class IEvent; } }

namespace paras {

/*
 * I/O event scan list: the PARAS equivalent of an EPICS IOSCANPVT.
 *
 * Device support creates one list per interrupt source (for example one per
 * hardware channel), keeps it for the life of the program, and hands it to
 * the IOC from DeviceSupport::getIoIntInfo(). The IOC also creates one list
 * per EVNT name for SCAN "Event" records.
 *
 * When the source fires, the device calls scanIoRequest(list), or
 * scanIoRequestFromIsr(list) inside an interrupt handler. That only marks
 * the list pending and wakes the I/O scan task; every record on the list is
 * then processed on that task, never in the caller's context. Requests that
 * arrive before the list has been processed are coalesced into one pass.
 *
 * Without the scanner component (PARAS_SCANNER=n), or before the scan task
 * starts, a request only sets the pending flag.
 */
/**
 * @brief Typical use in a device support:
 *     struct Channel { paras::IoScanList scanList; ... };       // private data
 *     long getIoIntInfo(int, PVRecord&, void* p, paras::IoScanList*& list)
 *     { list = &static_cast\<Channel*>(p)->scanList; return 0; }
 * in the acquisition task, when new data is there:
 *     paras::scanIoRequest(&channel->scanList);
 */
class IoScanList
{
public:
    explicit IoScanList(const std::string& name = std::string());

    /** @brief The list's name. */
    const std::string& name() const { return name_; }

    void request();
    void requestFromIsr();

    /**
     * @brief Scan-service interface.
     *
     * Records on one list may have different PRIO (LOW, MEDIUM, HIGH): each
     * priority's service attaches to its own slot (0..kPriorities-1), and a
     * request wakes every attached slot, as EPICS scanIoRequest() queues the
     * list on each priority's callback task. attach() is called only while that
     * service is stopped; takePending() only by that service's task.
     */
    static const int kPriorities = 3;
    void attach(pva::osal::IEvent* wakeup, int priority = 0);
    bool takePending(int priority = 0);

private:
    IoScanList(const IoScanList&);
    IoScanList& operator=(const IoScanList&);

    std::string name_;
    pva::osal::Atomic<bool> pending_[kPriorities];
    pva::osal::Atomic<pva::osal::IEvent*> wakeup_[kPriorities];
};

/**
 * @brief EPICS-style entry points for device support.
 *
 * Safe with a null list.
 */
void scanIoRequest(IoScanList* list);
void scanIoRequestFromIsr(IoScanList* list);

} // namespace paras

#endif
