// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALWorkQueue.cpp
 * @brief A pool of worker tasks taking jobs from a queue: submit() returns at
 *        once and a worker runs the job later.
 *
 * Implements OSALWorkQueue.h.
 */
#include "OSALWorkQueue.h"
#include "OSALTask.h"
#include "OSALEvent.h"
#include "OSALMutex.h"

#include <deque>
#include <vector>
#include <new>
#include <string>

namespace pva { namespace osal {
namespace {

/**
 * @brief Portable implementation composed only from OSAL primitives.  Each worker
 * owns a wake event so a burst of submissions cannot strand workers when
 * binary-event signals coalesce.  Jobs are removed under the queue mutex and
 * executed after releasing it; device I/O must never hold the queue lock.
 */
class OSALWorkQueue : public IWorkQueue
{
public:
    /**
     * @brief `count` workers sharing a queue of at most `capacity` jobs, each
     *        with a stack of `stackBytes`.
     *
     * One wake-up event per worker is made here; valid() says whether all could
     * be.
     */
    OSALWorkQueue(unsigned int count, std::size_t capacity,
                  const char* name, unsigned int stackBytes)
        : count_(count), capacity_(capacity), name_(name ? name : "PARASWork"),
          stackBytes_(stackBytes), mutex_(createMutex()), stopping_(false),
          started_(false)
    {
        for(unsigned int i = 0; i < count_; ++i)
        {
            IEvent* event = createEvent();
            if(event == 0) { releaseEvents(); return; }
            events_.push_back(event);
        }
    }

    /**
     * @brief Stops and joins the workers, then frees the events and the mutex.
     */
    ~OSALWorkQueue() override
    {
        shutdown();
        join();
        for(std::size_t i = 0; i < tasks_.size(); ++i) delete tasks_[i];
        releaseEvents();
        delete mutex_;
    }

    /** @brief The PARAS priority of the workers (before start()). */
    void setPriority(int priority) { priority_ = priority; }   // before start()
    /**
     * @brief True when the mutex and every event were created and the sizes are
     *        not zero.
     */
    bool valid() const { return mutex_ != 0 && events_.size() == count_ && count_ > 0 && capacity_ > 0; }

    bool start() override
    {
        if(!valid() || started_) return false;
        {
            LockGuard guard(*mutex_);
            if(started_) return false;
            stopping_ = false;
        }
        for(unsigned int i = 0; i < count_; ++i)
        {
            ITask* task = createTask([this, i]() { worker(i); }, name_.c_str(), stackBytes_, priority_);
            if(task == 0 || !task->start())
            {
                delete task;
                shutdown();
                join();
                return false;
            }
            tasks_.push_back(task);
        }
        {
            LockGuard guard(*mutex_);
            started_ = true;
        }
        return true;
    }

    bool submit(const std::function<void()>& job) override
    {
        if(!job) return false;
        {
            LockGuard guard(*mutex_);
            if(!started_ || stopping_ || jobs_.size() >= capacity_) return false;
            jobs_.push_back(job);
        }
        /* Wake all workers: each checks the shared queue under the mutex. */
        for(std::size_t i = 0; i < events_.size(); ++i) events_[i]->signal();
        return true;
    }

    void shutdown() override
    {
        if(mutex_ == 0) return;
        {
            LockGuard guard(*mutex_);
            stopping_ = true;
        }
        for(std::size_t i = 0; i < events_.size(); ++i) events_[i]->signal();
    }

    void join() override
    {
        for(std::size_t i = 0; i < tasks_.size(); ++i)
            if(tasks_[i] != 0) tasks_[i]->join();
        if(mutex_ != 0)
        {
            LockGuard guard(*mutex_);
            started_ = false;
        }
    }

    std::size_t queued() const override
    {
        if(mutex_ == 0) return 0;
        LockGuard guard(*mutex_);
        return jobs_.size();
    }

private:
    /**
     * @brief The loop of worker `index`: take the oldest job and run it
     *        (outside the lock); wait on its event when the queue is empty; end
     *        when stopping and the queue is empty.
     */
    void worker(unsigned int index)
    {
        for(;;)
        {
            std::function<void()> job;
            bool done = false;
            {
                LockGuard guard(*mutex_);
                if(!jobs_.empty())
                {
                    job = jobs_.front();
                    jobs_.pop_front();
                }
                else if(stopping_) done = true;
            }
            if(done) return;
            if(job)
            {
                try { job(); }
                catch(...) { /* One failed callback must not kill the worker. */ }
                continue;
            }
            events_[index]->wait();
        }
    }

    /** @brief Delete the wake-up events. */
    void releaseEvents()
    {
        for(std::size_t i = 0; i < events_.size(); ++i) delete events_[i];
        events_.clear();
    }

    unsigned int count_;
    std::size_t capacity_;
    std::string name_;
    unsigned int stackBytes_;
    int priority_ = -1;
    IMutex* mutex_;
    mutable std::deque<std::function<void()> > jobs_;
    std::vector<IEvent*> events_;
    std::vector<ITask*> tasks_;
    bool stopping_;
    bool started_;
};

} // namespace

IWorkQueue* createWorkQueue(unsigned int workers, std::size_t capacity,
                            const char* taskName, unsigned int stackBytes, int priority)
{
    OSALWorkQueue* queue = new(std::nothrow) OSALWorkQueue(workers, capacity, taskName, stackBytes);
    if(queue != 0)
        queue->setPriority(priority);
    if(queue == 0 || !queue->valid()) { delete queue; return 0; }
    return queue;
}

} } // namespace pva::osal
