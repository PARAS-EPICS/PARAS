// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALTimerEventFreeRTOS.cpp
 * @brief Periodic and one-shot timers (OSALTimerEvent.h): start(periodMs,
 *        periodic), then a task loops on wait(), which returns at each expiry.
 *
 * This is what drives the periodic scan rates (.1 second ... 10 second). An
 * expiry missed while the task was busy is not queued: the next wait() returns
 * once, not once per missed period, so a slow scan does not run several times
 * in a burst. FreeRTOS: a software timer (xTimerCreate) whose callback gives a
 * binary semaphore; wait() takes it. Resolution is the tick (1 ms at 1 kHz).
 */
#include "OSALTimerEvent.h"
#include "OSALConfig.h"

#if OSAL_IS_FREERTOS

extern "C" {
#include "FreeRTOS.h"
#include "task.h"
#include "timers.h"
#include "semphr.h"
}

namespace pva {
namespace osal {

/**
 * @brief ITimerEvent on a FreeRTOS software timer that gives a binary semaphore
 *        on expiry.
 */
class FreeRTOSTimerEvent : public ITimerEvent
{
public:
    /** @brief Creates the timer (not started) and the semaphore. */
    FreeRTOSTimerEvent()
        : timer_(0), event_(xSemaphoreCreateBinary()), running_(false), cancelled_(true),
          periodic_(false)
    {
        timer_ = xTimerCreate("PARASTimer", 1, pdTRUE,
                              this, &FreeRTOSTimerEvent::timerCallback);
    }

    /** @brief Stops and deletes the timer. */
    ~FreeRTOSTimerEvent() override
    {
        stop();
        if(timer_ != 0)
        {
            xTimerDelete(timer_, portMAX_DELAY);
            timer_ = 0;
        }
        if(event_ != 0)
        {
            vSemaphoreDelete(event_);
            event_ = 0;
        }
    }

    bool start(unsigned int periodMs, bool periodic) override
    {
        if(timer_ == 0 || event_ == 0 || periodMs == 0)
            return false;

        TickType_t ticks = pdMS_TO_TICKS(periodMs);
        if(ticks == 0)
            ticks = 1;

        /* Drain a pending event from a previous run before rearming. */
        while(xSemaphoreTake(event_, 0) == pdTRUE) {}

        running_ = true;
        cancelled_ = false;
        periodic_ = periodic;
        if(xTimerChangePeriod(timer_, ticks, portMAX_DELAY) != pdPASS)
        {
            running_ = false;
            cancelled_ = true;
            return false;
        }
        return true;
    }

    void stop() override
    {
        running_ = false;
        cancelled_ = true;
        if(timer_ != 0)
            xTimerStop(timer_, portMAX_DELAY);
        if(event_ != 0)
        {
            while(xSemaphoreTake(event_, 0) == pdTRUE) {}
            xSemaphoreGive(event_); /* release a blocked wait() */
        }
    }

    bool wait() override
    {
        if(event_ == 0)
            return false;

        if(xSemaphoreTake(event_, portMAX_DELAY) != pdTRUE)
            return false;
        return !cancelled_;
    }

private:
    /**
     * @brief FreeRTOS timer callback (timer service task): a one-shot timer
     *        stops itself, then the semaphore is given to wake wait().
     */
    static void timerCallback(TimerHandle_t timer)
    {
        FreeRTOSTimerEvent* self = static_cast<FreeRTOSTimerEvent*>(
            pvTimerGetTimerID(timer));
        if(self != 0 && self->event_ != 0)
        {
            if(!self->periodic_)
                xTimerStop(timer, 0);
            xSemaphoreGive(self->event_);
        }
    }

    TimerHandle_t timer_;
    SemaphoreHandle_t event_;
    volatile bool running_;
    volatile bool cancelled_;
    bool periodic_;
};

ITimerEvent* createTimerEvent()
{
    return new FreeRTOSTimerEvent();
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_FREERTOS */
