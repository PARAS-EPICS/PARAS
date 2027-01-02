/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file OSALTimerEvent.h
 * @brief OSAL timer event: a periodic or one-shot timer that a task waits on,
 *        without drift.
 */
#ifndef OSAL_TIMER_EVENT_H_
#define OSAL_TIMER_EVENT_H_

namespace pva {
namespace osal {

/*
 * Waitable timer event.
 *
 * start() arms the timer. wait() returns true for an expiration and false
 * when stop() cancels the wait. Only one thread should call wait() on a
 * given timer event. Periodic timers use a stable schedule rather than
 * adding processing time to every period.
 */
/**
 * @brief Typical use, a periodic task (as the adda control loop does):
 *     ITimerEvent* t = createTimerEvent();
 *     t->start(10, true);              // every 10 ms
 *     while(t->wait()) { ... }         // one pass per period; stop() ends it
 * The next expiry is computed from the schedule, not from when wait()
 * returned, so the period does not drift.
 */
class ITimerEvent
{
public:
    /**
     * @brief Frees the timer.
     *
     * Stop it first if a task may be waiting.
     */
    virtual ~ITimerEvent() {}

    /**
     * @brief Arm the timer: expire after `periodMs`, and every `periodMs` after
     *        that when `periodic`.
     *
     * @return false when the OS timer could not be armed
     */
    virtual bool start(unsigned int periodMs, bool periodic) = 0;
    /** @brief Disarm the timer and make a waiting wait() return false. */
    virtual void stop() = 0;
    /**
     * @brief Wait for the next expiry.
     *
     * @return true for an expiry, false when stop() was called
     */
    virtual bool wait() = 0;
};

/**
 * @brief A new, unarmed timer event (null if the OS object cannot be made).
 *
 * The caller deletes it.
 */
ITimerEvent* createTimerEvent();

} // namespace osal
} // namespace pva

#endif /* OSAL_TIMER_EVENT_H_ */
