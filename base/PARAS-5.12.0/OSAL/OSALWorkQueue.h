/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file OSALWorkQueue.h
 * @brief A pool of worker tasks taking jobs from a queue: submit() returns at
 *        once and a worker runs the job later.
 */
#ifndef PARAS_OSAL_WORK_QUEUE_H
#define PARAS_OSAL_WORK_QUEUE_H

#include <cstddef>
#include <functional>

namespace pva { namespace osal {

/*
 * Bounded worker queue shared by every PARAS OSAL port.  The interface hides
 * task creation, wake-up, locking and shutdown; device-support code submits
 * work without depending on an operating-system threading API.
 *
 * shutdown() stops accepting new work and drains already accepted jobs.
 * join() waits for all workers.  Destroy only after join() has returned.
 */
/**
 * @brief A pool of worker tasks taking jobs from a queue: submit() returns at
 *        once and a worker runs the job later.
 *
 * Use it to move slow work (a file write, a network request) off a task that
 * must stay responsive. submit() returns false when the queue is full
 * (`capacity`), instead of blocking.
 */
class IWorkQueue
{
public:
    virtual ~IWorkQueue() {}
    virtual bool start() = 0;
    virtual bool submit(const std::function<void()>& job) = 0;
    virtual void shutdown() = 0;
    virtual void join() = 0;
    virtual std::size_t queued() const = 0;
};

/** @brief Returns null if any OSAL primitive cannot be allocated. */
IWorkQueue* createWorkQueue(unsigned int workers,
                            std::size_t capacity,
                            const char* taskName,
                            unsigned int stackBytes,
                            int priority = -1);   ///< PARAS priority (OSALTask.h); -1: port default

} } // namespace pva::osal
#endif
