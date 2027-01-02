// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file IoScanService.cpp
 * @brief Processes records on SCAN "I/O Intr" and SCAN "Event" when their
 *        IoScanList is requested.
 *
 * Implements IoScanService.h.
 */
#include "IoScanService.h"

#include <algorithm>

namespace paras {

namespace {

const int kIoScanTaskPriority[IoScanList::kPriorities] = {
    pva::osal::kPriorityIoScanLow, pva::osal::kPriorityIoScanMedium, pva::osal::kPriorityIoScanHigh };
const char* const kIoScanTaskName[IoScanList::kPriorities] = { "PARASIoScanL", "PARASIoScanM", "PARASIoScanH" };

} // namespace

/**
 * @brief The I/O Intr scan task (one per priority): it sleeps until some device
 *        calls scanIoRequest(), then processes every record on each list that
 *        is pending.
 *
 * The device's own task or interrupt handler only marks the list and wakes this
 * task, so records are never processed in interrupt context or on a device's
 * task.
 */
IoScanService::IoScanService(int priority)
    : mutex_(pva::osal::createMutex()),
      wakeup_(pva::osal::createEvent()),
      task_(nullptr),
      priority_(priority < 0 ? 0 : (priority >= IoScanList::kPriorities ? IoScanList::kPriorities - 1 : priority)),
      stopping_(false),
      running_(false)
{
}

/** @brief Stops the task and detaches the lists from its wake-up event. */
IoScanService::~IoScanService()
{
    stop();
    /* Lists usually outlive the service (device support keeps them), so
     * detach them before the event they point to is destroyed. */
    for(std::size_t i = 0; i < lists_.size(); ++i)
        lists_[i]->attach(nullptr, priority_);
    delete wakeup_;
    delete mutex_;
}

/**
 * @brief Put a record on an I/O Intr list served by this task (priority).
 *
 * Only before start(), and one entry per record.
 */
bool IoScanService::add(IoScanList* list,
                        const std::string& recordName,
                        const std::function<void()>& callback)
{
    pva::osal::LockGuard lock(*mutex_);
    if(running_ || list == nullptr || wakeup_ == nullptr || !callback)
        return false;

    for(std::size_t i = 0; i < entries_.size(); ++i)
        if(entries_[i].recordName == recordName)
            return false;

    Entry entry;
    entry.list = list;
    entry.recordName = recordName;
    entry.callback = callback;
    entries_.push_back(entry);

    if(std::find(lists_.begin(), lists_.end(), list) == lists_.end())
    {
        lists_.push_back(list);
        list->attach(wakeup_, priority_);
    }
    return true;
}

/** @brief Take a record off its list (only while stopped). */
bool IoScanService::remove(const std::string& recordName)
{
    pva::osal::LockGuard lock(*mutex_);
    if(running_)
        return false;

    for(std::vector<Entry>::iterator it = entries_.begin(); it != entries_.end(); ++it)
    {
        if(it->recordName != recordName)
            continue;
        IoScanList* list = it->list;
        entries_.erase(it);

        bool stillUsed = false;
        for(std::size_t i = 0; i < entries_.size(); ++i)
            stillUsed = stillUsed || entries_[i].list == list;
        if(!stillUsed)
        {
            lists_.erase(std::find(lists_.begin(), lists_.end(), list));
            list->attach(nullptr, priority_);
        }
        return true;
    }
    return false;
}

/**
 * @brief Start the task, if any record is I/O-scanned at this priority.
 *
 * A request made before the task existed is served at once.
 */
bool IoScanService::start()
{
    pva::osal::LockGuard lock(*mutex_);
    if(running_)
        return true;
    if(entries_.empty())
        return true;   // nothing I/O-scanned: no task needed
    if(wakeup_ == nullptr)
        return false;

    stopping_ = false;
    task_ = pva::osal::createTask([this]() { run(); }, kIoScanTaskName[priority_], 0,
                                  kIoScanTaskPriority[priority_]);
    if(task_ == nullptr || !task_->start())
    {
        delete task_;
        task_ = nullptr;
        return false;
    }
    running_ = true;

    /* A request may have arrived before the task existed. */
    wakeup_->signal();
    return true;
}

/** @brief Stop and join the task. */
void IoScanService::stop()
{
    pva::osal::ITask* task = nullptr;
    {
        pva::osal::LockGuard lock(*mutex_);
        if(!running_)
            return;
        stopping_ = true;
        task = task_;
        task_ = nullptr;
    }

    wakeup_->signal();
    task->join();
    delete task;

    pva::osal::LockGuard lock(*mutex_);
    running_ = false;
}

/** @brief True while the task runs. */
bool IoScanService::isRunning() const
{
    pva::osal::LockGuard lock(*mutex_);
    return running_;
}

/**
 * @brief The task: process the records of every list marked pending, then wait
 *        for the next scanIoRequest().
 *
 * Lists are checked before each wait, so a request made before the first wait
 * (an interrupt during start-up) is not lost.
 */
void IoScanService::run()
{
    /* Check the lists before each wait, not after: a request made before
     * this task first waited (an ISR during start-up, whose signal an OS may
     * drop then; OSALEvent.h) is still served at once. */
    for(;;)
    {
        if(stopping_)
            return;

        /* entries_ and lists_ are immutable while running. */
        for(std::size_t l = 0; l < lists_.size(); ++l)
        {
            IoScanList* list = lists_[l];
            if(!list->takePending(priority_))
                continue;
            for(std::size_t e = 0; e < entries_.size(); ++e)
                if(entries_[e].list == list)
                    entries_[e].callback();
        }
        wakeup_->wait();
    }
}

} // namespace paras
