/* SPDX-License-Identifier: LicenseRef-PARAS */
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
class ITimerEvent
{
public:
    virtual ~ITimerEvent() {}

    virtual bool start(unsigned int periodMs, bool periodic) = 0;
    virtual void stop() = 0;
    virtual bool wait() = 0;
};

ITimerEvent* createTimerEvent();

} // namespace osal
} // namespace pva

#endif /* OSAL_TIMER_EVENT_H_ */
