// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALMutexFreeRTOS.cpp
 * @brief FreeRTOS implementation of the PVA OSAL mutex interface.
 */

#include "OSALMutex.h"
#include "OSALConfig.h"

#if OSAL_IS_FREERTOS

extern "C" {
#include "FreeRTOS.h"
#include "semphr.h"
}

namespace pva {
namespace osal {

class FreeRTOSMutex final : public IMutex
{
public:
    FreeRTOSMutex()
        : mutex_(xSemaphoreCreateMutex())
    {
    }

    ~FreeRTOSMutex() override
    {
        if(mutex_ != nullptr)
            vSemaphoreDelete(mutex_);
    }

    void lock() override
    {
        if(mutex_ != nullptr)
            xSemaphoreTake(
                mutex_,
                portMAX_DELAY);
    }

    void unlock() override
    {
        if(mutex_ != nullptr)
            xSemaphoreGive(mutex_);
    }

    bool tryLock() override
    {
        return mutex_ != nullptr && xSemaphoreTake(mutex_, 0) == pdTRUE;
    }

private:
    SemaphoreHandle_t mutex_;
};



class FreeRTOSRecursiveMutex final : public IMutex
{
public:
    FreeRTOSRecursiveMutex() : mutex_(xSemaphoreCreateRecursiveMutex()) {}
    ~FreeRTOSRecursiveMutex() override { if(mutex_ != nullptr) vSemaphoreDelete(mutex_); }
    void lock() override { if(mutex_ != nullptr) xSemaphoreTakeRecursive(mutex_, portMAX_DELAY); }
    void unlock() override { if(mutex_ != nullptr) xSemaphoreGiveRecursive(mutex_); }
    bool tryLock() override { return mutex_ != nullptr && xSemaphoreTakeRecursive(mutex_, 0) == pdTRUE; }
private:
    SemaphoreHandle_t mutex_;
};

IMutex* createMutex()
{
    FreeRTOSMutex* mutex = new FreeRTOSMutex();
    return mutex;
}
IMutex* createRecursiveMutex()
{
    return new FreeRTOSRecursiveMutex();
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_FREERTOS */
