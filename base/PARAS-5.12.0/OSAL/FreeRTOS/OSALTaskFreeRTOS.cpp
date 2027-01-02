// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALTaskFreeRTOS.cpp
 * @brief FreeRTOS implementation of the PVA OSAL task interface.
 */

#include "OSALTask.h"
#include "OSALConfig.h"

#if OSAL_IS_FREERTOS

extern "C" {
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
}

namespace pva {
namespace osal {

#ifndef PVA_OSAL_FREERTOS_TASK_STACK
#define PVA_OSAL_FREERTOS_TASK_STACK (configMINIMAL_STACK_SIZE * 4)
#endif

/* Smallest stack any PARAS task gets, in bytes (0 = no floor). A board with
 * plenty of RAM sets it so every task, including those that ask for a small
 * explicit size (CA circuits, PVA monitor senders, device support), gets at
 * least this much. ZynqMP: ZYNQMP_TASK_STACK_KB in config/freertos_zynqmp.mk. */
#ifndef PARAS_TASK_STACK_MIN_BYTES
#define PARAS_TASK_STACK_MIN_BYTES 0u
#endif

#ifndef PVA_OSAL_FREERTOS_TASK_PRIORITY
#define PVA_OSAL_FREERTOS_TASK_PRIORITY (tskIDLE_PRIORITY + 1)
#endif

/* PARAS priority 0..99 (OSALTask.h) to a FreeRTOS priority: linear over
 * tskIDLE_PRIORITY+1 .. configMAX_PRIORITIES-1, so no PARAS task runs at
 * idle priority or at the top level, which stays free for the BSP. */
#ifndef PARAS_FREERTOS_PRIORITY
#define PARAS_FREERTOS_PRIORITY(p) \
    (tskIDLE_PRIORITY + 1 + (static_cast<UBaseType_t>(p) * (configMAX_PRIORITIES - 2)) / 99)
#endif

namespace {

/**
 * @brief FreeRTOS priority for a PARAS priority (kTaskPriorityDefault:
 *        PVA_OSAL_FREERTOS_TASK_PRIORITY).
 */
UBaseType_t freertosPriority(int priority)
{
    if(priority < 0)
        return PVA_OSAL_FREERTOS_TASK_PRIORITY;
    return static_cast<UBaseType_t>(PARAS_FREERTOS_PRIORITY(priority > 99 ? 99 : priority));
}

} // namespace

/**
 * @brief Heap-owned because a detached FreeRTOS task may outlive the ITask
 *        wrapper.
 *
 * The optional semaphore is used only by joinable tasks.
 */
struct FreeRTOSTaskContext
{
    std::function<void()> function;
    SemaphoreHandle_t done;
};

/**
 * @brief ITask on a FreeRTOS task; a binary semaphore given when the function
 *        returns makes join() possible.
 */
class FreeRTOSTask final : public ITask
{
public:
    /**
     * @brief A task that will run `function` with this name, stack (in words)
     *        and FreeRTOS priority.
     */
    FreeRTOSTask(
        const std::function<void()>& function,
        const char* name,
        configSTACK_DEPTH_TYPE stackWords,
        UBaseType_t priority)
        : function_(function),
          name_(name),
          stackWords_(stackWords),
          priority_(priority),
          started_(false),
          done_(xSemaphoreCreateBinary())
    {
    }

    /** @brief Joins the task, then deletes the semaphore. */
    ~FreeRTOSTask() override
    {
        join();
        if(done_ != nullptr)
            vSemaphoreDelete(done_);
    }

    bool start() override
    {
        if(started_ || done_ == nullptr)
            return false;

        FreeRTOSTaskContext* context =
            new FreeRTOSTaskContext();

        if(context == nullptr)
            return false;

        context->function = function_;
        context->done = done_;

        TaskHandle_t handle = nullptr;

        BaseType_t result =
            xTaskCreate(
                &FreeRTOSTask::taskEntry,
                name_,
                stackWords_,
                context,
                priority_,
                &handle);

        if(result != pdPASS)
        {
            delete context;
            return false;
        }

        started_ = true;
        return true;
    }

    bool startDetached() override
    {
        FreeRTOSTaskContext* context = nullptr;
        try
        {
            context = new FreeRTOSTaskContext();
            if(context == nullptr)
                return false;
            context->function = function_;
            context->done = nullptr;
        }
        catch(...)
        {
            delete context;
            return false;
        }

        TaskHandle_t handle = nullptr;
        BaseType_t result =
            xTaskCreate(
                &FreeRTOSTask::taskEntry,
                name_,
                stackWords_,
                context,
                priority_,
                &handle);

        if(result != pdPASS)
        {
            delete context;
            return false;
        }

        // The task context owns the callable and has no dependency on this
        // wrapper. FreeRTOS reclaims the task stack/TCB after self-delete.
        return true;
    }

    void join() override
    {
        if(started_ && done_ != nullptr)
        {
            xSemaphoreTake(done_, portMAX_DELAY);
            started_ = false;
        }
    }

private:
    /**
     * @brief FreeRTOS entry point.
     *
     * Copy everything needed from the context before releasing it; a detached
     * worker must never dereference its wrapper.
     */
    static void taskEntry(void* parameter)
    {
        FreeRTOSTaskContext* context =
            static_cast<FreeRTOSTaskContext*>(parameter);

        if(context != nullptr)
        {
            context->function();
            SemaphoreHandle_t done = context->done;
            delete context;
            if(done != nullptr)
                xSemaphoreGive(done);
        }

        vTaskDelete(nullptr);
    }

private:
    std::function<void()> function_;
    const char* name_;
    configSTACK_DEPTH_TYPE stackWords_;
    UBaseType_t priority_;
    bool started_;
    SemaphoreHandle_t done_;
};


ITask* createTask(
    const std::function<void()>& function)
{
    return new FreeRTOSTask(function, "PVATask", PVA_OSAL_FREERTOS_TASK_STACK,
                            PVA_OSAL_FREERTOS_TASK_PRIORITY);
}

/**
 * @brief A task with a name, stack size in bytes (rounded up to stack words; 0
 *        for the default, never below the minimum) and a PARAS priority.
 */
ITask* createTask(
    const std::function<void()>& function,
    const char* name,
    unsigned int stackBytes,
    int priority)
{
    configSTACK_DEPTH_TYPE words = stackBytes == 0
        ? static_cast<configSTACK_DEPTH_TYPE>(PVA_OSAL_FREERTOS_TASK_STACK)
        : static_cast<configSTACK_DEPTH_TYPE>(
              (stackBytes + sizeof(StackType_t) - 1) / sizeof(StackType_t));
    const configSTACK_DEPTH_TYPE minWords = static_cast<configSTACK_DEPTH_TYPE>(
        (PARAS_TASK_STACK_MIN_BYTES + sizeof(StackType_t) - 1) / sizeof(StackType_t));
    if(words < minWords)
        words = minWords;
    return new FreeRTOSTask(function, name != nullptr ? name : "PVATask", words,
                            freertosPriority(priority));
}

ITask* createTask(
    const std::function<void()>& function,
    const char* name,
    unsigned int stackBytes)
{
    return createTask(function, name, stackBytes, kTaskPriorityDefault);
}

int nativeTaskPriority(int priority)
{
    return static_cast<int>(freertosPriority(priority));
}

void sleepMilliseconds(unsigned int milliseconds)
{
    TickType_t ticks = pdMS_TO_TICKS(milliseconds);
    if(milliseconds > 0u && ticks == 0)
        ticks = 1;
    if(ticks == 0)
        taskYIELD();
    else
        vTaskDelay(ticks);
}

unsigned int currentTaskStackHighWaterBytes()
{
#if ( INCLUDE_uxTaskGetStackHighWaterMark == 1 )
    return static_cast<unsigned int>(uxTaskGetStackHighWaterMark(nullptr)) *
           static_cast<unsigned int>(sizeof(StackType_t));
#else
    return 0;  // enable INCLUDE_uxTaskGetStackHighWaterMark in FreeRTOSConfig.h
#endif
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_FREERTOS */
