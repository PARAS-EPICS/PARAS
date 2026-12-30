// SPDX-License-Identifier: LicenseRef-PARAS
#include "OSALEvent.h"
#include "OSALConfig.h"

#if OSAL_IS_FREERTOS

extern "C" {
#include "FreeRTOS.h"
#include "semphr.h"
}

namespace pva {
namespace osal {

/* A FreeRTOS binary semaphore has exactly the auto-reset, coalescing
 * semantics IEvent documents: giving an already-given semaphore is a no-op. */
class FreeRTOSEvent final : public IEvent
{
public:
    FreeRTOSEvent() : semaphore_(xSemaphoreCreateBinary()) {}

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
