// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ScannerService.cpp
 * @brief Portable periodic scanner. The scanner owns scheduling only; callbacks
 *        perform the actual record processing and are always called without the
 *        scanner registry lock held.
 *
 * Implements ScannerService.h.
 */
#include "ScannerService.h"

namespace paras {

namespace {

const int kScanTaskPriority[3] = {
    pva::osal::kPriorityScanLow, pva::osal::kPriorityScanMedium, pva::osal::kPriorityScanHigh };
const char* const kScanTaskName[3] = { "PARASScan", "PARASScanM", "PARASScanH" };

} // namespace

/**
 * @brief The periodic scanner (SCAN "1 second", ".1 second" ...): one task that
 *        wakes every tick and processes each record whose period has elapsed.
 *
 * Periods are counted in ticks, so a record's period is a whole number of
 * ticks.
 */
ScannerService::ScannerService(unsigned int tickMs, int priority)
    : tickMs_(tickMs == 0 ? 10 : tickMs),
      priority_(priority < 0 ? 0 : (priority > 2 ? 2 : priority)),
      mutex_(pva::osal::createMutex()),
      timer_(pva::osal::createTimerEvent()),
      task_(0), running_(false), started_(false)
{
}

/** @brief Stops the task, then frees the task, timer and mutex. */
ScannerService::~ScannerService()
{
    stop();
    delete task_;
    delete timer_;
    delete mutex_;
}

/**
 * @brief Add a periodic callback (a record's scan).
 *
 * The period is rounded up to whole ticks; only before start(), and one entry
 * per name.
 */
bool ScannerService::registerPeriodic(
    const std::string& name,
    unsigned int periodMs,
    const std::function<void()>& callback)
{
    if(name.empty() || periodMs == 0 || !callback || mutex_ == 0)
        return false;

    pva::osal::LockGuard guard(*mutex_);
    if(entries_.find(name) != entries_.end())
        return false;

    Entry entry;
    entry.periodTicks = (periodMs + tickMs_ - 1) / tickMs_;
    if(entry.periodTicks == 0)
        entry.periodTicks = 1;
    entry.elapsedTicks = 0;
    entry.callback = callback;
    entries_[name] = entry;
    return true;
}

/**
 * @brief Stop scanning the entry `name`.
 *
 * @return false when it was not registered
 */
bool ScannerService::unregister(const std::string& name)
{
    if(mutex_ == 0)
        return false;
    pva::osal::LockGuard guard(*mutex_);
    return entries_.erase(name) != 0;
}

/** @brief Start the task, if any record scans at this priority. */
bool ScannerService::start()
{
    if(started_ || timer_ == 0 || mutex_ == 0)
        return false;
    if(priority_ != 0)
    {
        pva::osal::LockGuard guard(*mutex_);
        if(entries_.empty())
            return true;   // no records at this PRIO: no task
    }

    {
        pva::osal::LockGuard guard(*mutex_);
        running_ = true;
        started_ = true;
    }

    if(!timer_->start(tickMs_, true))
    {
        pva::osal::LockGuard guard(*mutex_);
        running_ = false;
        started_ = false;
        return false;
    }

    task_ = pva::osal::createTask([this]() { run(); }, kScanTaskName[priority_], 0, kScanTaskPriority[priority_]);
    if(task_ == 0 || !task_->start())
    {
        timer_->stop();
        pva::osal::LockGuard guard(*mutex_);
        running_ = false;
        started_ = false;
        delete task_;
        task_ = 0;
        return false;
    }
    return true;
}

/** @brief Stop the task and wait for it. */
void ScannerService::stop()
{
    if(!started_)
        return;

    {
        pva::osal::LockGuard guard(*mutex_);
        running_ = false;
    }
    timer_->stop();
    if(task_ != 0)
        task_->join();
    started_ = false;
}

/** @brief True while the task runs. */
bool ScannerService::isRunning() const
{
    if(mutex_ == 0)
        return false;
    pva::osal::LockGuard guard(*mutex_);
    return running_;
}

/**
 * @brief Wait for timer ticks, determine which callbacks are due, and run
 *        callbacks outside the registry lock.
 *
 * Re-check registration before invocation so a callback removed after the
 * due-list snapshot is not started unnecessarily. Each tick: under the lock,
 * count every entry's ticks and collect those that are due; then, with the lock
 * released, process them. Processing can take time and may register or remove
 * entries, so it must never run while the scanner's lock is held.
 */
void ScannerService::run()
{
    while(true)
    {
        if(!timer_->wait())
        {
            pva::osal::LockGuard guard(*mutex_);
            if(!running_)
                break;
            continue;
        }

        std::map<std::string, std::function<void()> > due;
        {
            pva::osal::LockGuard guard(*mutex_);
            if(!running_)
                break;

            for(std::map<std::string, Entry>::iterator it = entries_.begin();
                it != entries_.end(); ++it)
            {
                Entry& entry = it->second;
                ++entry.elapsedTicks;
                if(entry.elapsedTicks >= entry.periodTicks)
                {
                    entry.elapsedTicks = 0;
                    due[it->first] = entry.callback;
                }
            }
        }

        /* Never call record processing while holding the scanner lock. */
        for(std::map<std::string, std::function<void()> >::iterator it = due.begin();
            it != due.end(); ++it)
        {
            bool stillRegistered = false;
            {
                pva::osal::LockGuard guard(*mutex_);
                stillRegistered = running_ && entries_.find(it->first) != entries_.end();
            }
            if(stillRegistered)
                it->second();
        }
    }
}

} // namespace paras
