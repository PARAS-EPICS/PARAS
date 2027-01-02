/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file IoScanService.h
 * @brief Processes records on SCAN "I/O Intr" and SCAN "Event" when their
 *        IoScanList is requested.
 */
#ifndef PARAS_IO_SCAN_SERVICE_H
#define PARAS_IO_SCAN_SERVICE_H

#include "OSALAtomic.h"
#include <functional>
#include <string>
#include <vector>

#include "IOC/IoScan.h"
#include "OSAL/OSALEvent.h"
#include "OSAL/OSALMutex.h"
#include "OSAL/OSALTask.h"

namespace paras {

/**
 * @brief Processes records on SCAN "I/O Intr" and SCAN "Event" when their
 *        IoScanList is requested.
 *
 * One task serves every list.
 *
 * Records are added and removed only while the service is stopped (IOC
 * initialization), so the task reads the entry table without a lock.
 * Callbacks run on the service task and must not block for long, since
 * they delay every other I/O-scanned record.
 */
class IoScanService
{
public:
    /**
     * @brief `priority`: the PRIO this service serves (0 LOW, 1 MEDIUM, 2
     *        HIGH); its task runs at the matching kPriorityIoScan*
     *        (OSALTask.h).
     */
    explicit IoScanService(int priority = 0);
    ~IoScanService();
    /** @brief The PARAS priority of this service's task. */
    int priority() const { return priority_; }

    /**
     * @brief Register `callback` (process one record) on `list`.
     *
     * Only while stopped. Returns false if running, on a null list, or a
     * duplicate record name.
     */
    bool add(IoScanList* list,
             const std::string& recordName,
             const std::function<void()>& callback);
    bool remove(const std::string& recordName);

    bool start();
    void stop();
    bool isRunning() const;

private:
    /**
     * @brief One record on an I/O Intr list: the list, the record's name and
     *        what to call to process it.
     */
    struct Entry
    {
        IoScanList* list;
        std::string recordName;
        std::function<void()> callback;
    };

    IoScanService(const IoScanService&);
    IoScanService& operator=(const IoScanService&);

    void run();

    std::vector<Entry> entries_;
    std::vector<IoScanList*> lists_;
    pva::osal::IMutex* mutex_;
    pva::osal::IEvent* wakeup_;
    pva::osal::ITask* task_;
    int priority_;
    pva::osal::Atomic<bool> stopping_;
    bool running_;
};

} // namespace paras

#endif
