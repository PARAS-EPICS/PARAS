// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALEventFreeRTOS.cpp
 * @brief FreeRTOS events (OSALEvent.h): a binary semaphore. signal() gives it,
 *        wait() takes it, so several signals before a wait count as one.
 *        signalFromIsr() uses the FromISR call and yields at interrupt exit, so
 *        a higher-priority waiter runs at once (how I/O Intr records react to
 *        an interrupt).
 */
#include "OSALEvent.h"
#include "OSALConfig.h"

#if OSAL_IS_FREERTOS

extern "C" {
#include "FreeRTOS.h"
#include "semphr.h"
}

namespace pva {
namespace osal {

/**
 * @brief A FreeRTOS binary semaphore has exactly the auto-reset, coalescing
 *        semantics IEvent documents: giving an already-given semaphore is a
 *        no-op.
 */
class FreeRTOSEvent final : public IEvent
{
public:
    /** @brief A binary semaphore, not given yet. */
    FreeRTOSEvent() : semaphore_(xSemaphoreCreateBinary()) {}

    /** @brief Deletes the semaphore. */
    ~FreeRTOSEvent() override
    {
        if(semaphore_ != nullptr)
            vSemaphoreDelete(semaphore_);
    }

    void signal() override
    {
        if(semaphore_ != nullptr)
            xSemaphoreGive(semaphore_);
    }

    void signalFromIsr() override
    {
        if(semaphore_ == nullptr)
            return;
        BaseType_t higherPriorityTaskWoken = pdFALSE;
        xSemaphoreGiveFromISR(semaphore_, &higherPriorityTaskWoken);
        portYIELD_FROM_ISR(higherPriorityTaskWoken);
    }

    void wait() override
    {
        if(semaphore_ != nullptr)
            xSemaphoreTake(semaphore_, portMAX_DELAY);
    }

    /** @brief True when the semaphore was created. */
    bool valid() const { return semaphore_ != nullptr; }

private:
    SemaphoreHandle_t semaphore_;
};

IEvent* createEvent()
{
    /* Report creation failure (heap exhausted) to the caller instead of
     * returning an event whose wait() would return immediately. */
    FreeRTOSEvent* event = new FreeRTOSEvent();
    if(!event->valid())
    {
        delete event;
        return nullptr;
    }
    return event;
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_FREERTOS */
