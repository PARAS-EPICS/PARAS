/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ScannerService.h
 * @brief Portable periodic scanner. The scanner owns scheduling only; callbacks
 *        perform the actual record processing and are always called without the
 *        scanner registry lock held.
 */
#ifndef PARAS_SCANNER_SERVICE_H
#define PARAS_SCANNER_SERVICE_H

#include <functional>
#include <map>
#include <string>
#include "OSAL/OSALMutex.h"
#include "OSAL/OSALTask.h"
#include "OSAL/OSALTimerEvent.h"

namespace paras {

/**
 * @brief Portable periodic scanner.  The scanner owns scheduling only; callbacks
 * perform the actual record processing and are always called without the
 * scanner registry lock held.
 *
 * Initial implementation uses a configurable base tick (10 ms by default).
 * Periods are rounded up to a multiple of this tick.  Callback owners must
 * unregister records and stop the scanner before destroying callback state.
 */
class ScannerService
{
public:
    /**
     * @brief `priority`: the PRIO this scanner serves (0 LOW, 1 MEDIUM, 2
     *        HIGH); its task runs at the matching kPriorityScan* (OSALTask.h).
     *
     * A MEDIUM or HIGH scanner with no records starts no task.
     */
    explicit ScannerService(unsigned int tickMs = 10, int priority = 0);
    /** @brief The PARAS priority of this service's task. */
    int priority() const { return priority_; }
    ~ScannerService();

    bool registerPeriodic(const std::string& name,
                          unsigned int periodMs,
                          const std::function<void()>& callback);
    bool unregister(const std::string& name);

    bool start();
    void stop();
    bool isRunning() const;

private:
    /**
     * @brief One periodic entry: its period and elapsed time in ticks, and its
     *        callback.
     */
    struct Entry
    {
        unsigned int periodTicks;
        unsigned int elapsedTicks;
        std::function<void()> callback;
        /** @brief An empty entry. */
        Entry() : periodTicks(0), elapsedTicks(0), callback() {}
    };

    void run();

    unsigned int tickMs_;
    int priority_;
    mutable pva::osal::IMutex* mutex_;
    pva::osal::ITimerEvent* timer_;
    pva::osal::ITask* task_;
    bool running_;
    bool started_;
    std::map<std::string, Entry> entries_;
};

} // namespace paras

#endif
