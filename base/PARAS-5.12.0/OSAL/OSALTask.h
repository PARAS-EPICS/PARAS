/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file OSALTask.h
 * @brief OSAL task: create, start and join a task (thread) with a name,
 *        priority and stack size, on every OS.
 */
#ifndef OSAL_TASK_H_
#define OSAL_TASK_H_

#include <functional>

namespace pva {
namespace osal {

/**
 * @brief A task (thread): a function run concurrently, at a PARAS priority.
 *
 * start() creates a joinable worker whose completion can be awaited.
 * startDetached() transfers execution to a worker independent of this
 * wrapper; the worker must therefore own everything it needs to run.
 *
 * Typical use (a device's acquisition task):
 *     task_ = pva::osal::createTask([this]() { loop(); }, "adc", 0,
 *                                   pva::osal::kPriorityAcquisition);
 *     if(task_ == 0 || !task_->start()) ... error ...
 *     ...
 *     stop_.store(true); wake the task; task_->join(); delete task_;
 * The function runs in the new task; join() waits until it returns, so the
 * loop must check a stop flag and must not wait forever.
 */
class ITask
{
public:
    /**
     * @brief Frees the wrapper.
     *
     * A started, joinable task must be joined first.
     */
    virtual ~ITask() = default;

    /**
     * @brief Create the task and run the function in it.
     *
     * @return false when the OS could not create it
     */
    virtual bool start() = 0;

    /**
     * @brief Start a worker whose lifetime is independent of this wrapper.
     *
     * The worker must not access the ITask object after this returns.
     */
    virtual bool startDetached() = 0;

    /**
     * @brief Wait until the function of a task started with start() has
     *        returned.
     */
    virtual void join() = 0;
};

/**
 * @brief A task that will run `function`, with the platform's default name,
 *        stack and priority.
 *
 * Not started yet: call start(). The caller deletes it.
 */
ITask* createTask(const std::function<void()>& function);

/**
 * @brief Same, with a task name and stack size for platforms that use them.
 *        stackBytes == 0 selects the platform default.
 *
 * On FreeRTOS the size is rounded up to whole stack words; Linux ignores both
 * arguments.
 */
ITask* createTask(const std::function<void()>& function,
                  const char* name,
                  unsigned int stackBytes);

/**
 * @brief Task priorities.
 *
 * A PARAS priority is 0 (lowest) .. 99 (highest), the EPICS scale; each port
 * maps it onto its kernel's range, so the order below holds on every OS:
 *
 *   FreeRTOS   tskIDLE_PRIORITY+1 .. configMAX_PRIORITIES-1, linear
 *              (override with PARAS_FREERTOS_PRIORITY(p)). With few kernel
 *              levels neighbouring PARAS levels share one: use
 *              configMAX_PRIORITIES >= 16 for distinct scan priorities.
 *   uC/OS-III  PARAS_UCOS_PRIO_HIGHEST (99) .. PARAS_UCOS_PRIO_LOWEST (0);
 *              lower numbers run first. Defaults 5 .. 30.
 *   RTEMS      PARAS_RTEMS_PRIO_HIGHEST .. PARAS_RTEMS_PRIO_LOWEST;
 *              lower numbers run first. Defaults 100 .. 200.
 *   Zephyr     CONFIG_PARAS_ZEPHYR_PRIO_HIGHEST (2) .. the lowest application
 *              priority (CONFIG_NUM_PREEMPT_PRIORITIES - 1), preemptible;
 *              lower numbers run first.
 *   Linux      Ignored (all tasks time-shared), unless the environment sets
 *              PARAS_LINUX_RT_PRIORITIES=1 and the process may use
 *              SCHED_FIFO (root, CAP_SYS_NICE or an rtprio limit): then
 *              SCHED_FIFO at the PARAS priority. Refusal is logged once.
 *
 * kTaskPriorityDefault keeps each port's single priority of PARAS before
 * 4.3 (PVA_OSAL_FREERTOS_TASK_PRIORITY, PARAS_UCOS_TASK_PRIO,
 * PARAS_RTEMS_TASK_PRIO).
 *
 * The priorities PARAS gives its own tasks (docs/PRIORITIES.md), highest
 * first. Hardware interrupts are above all of them, set in the BSP.
 */
const int kTaskPriorityDefault = -1;

const int kPriorityAcquisition = 80;   ///< a fast device's acquisition task (interrupt bottom half)
const int kPriorityIoScanHigh  = 71;   ///< I/O Intr, PRIO HIGH   (EPICS callback HIGH)
const int kPriorityScanHigh    = 70;   ///< periodic, PRIO HIGH
const int kPriorityScanMedium  = 65;   ///< periodic, PRIO MEDIUM
const int kPriorityIoScanMedium = 64;  ///< I/O Intr, PRIO MEDIUM (EPICS callback MEDIUM)
const int kPriorityWorker      = 64;   ///< IOC worker: links, async completions
const int kPriorityScanLow     = 60;   ///< periodic, PRIO LOW (the default)
const int kPriorityIoScanLow   = 59;   ///< I/O Intr, PRIO LOW    (EPICS callback LOW)
const int kPriorityDevice      = 50;   ///< message-based device I/O (stream ports, Modbus)
const int kPriorityNetwork     = 30;   ///< CA/PVA circuits and monitor senders
const int kPriorityNetworkLow  = 20;   ///< CA/PVA search, accept, beacons

/**
 * @brief Same as createTask(function, name, stackBytes), at a PARAS priority
 *        (0..99, or kTaskPriorityDefault).
 */
ITask* createTask(const std::function<void()>& function,
                  const char* name,
                  unsigned int stackBytes,
                  int priority);

/**
 * @brief The kernel's value for a PARAS priority on this port (for logs and the
 *        dbior-style reports); on Linux without SCHED_FIFO, the PARAS value.
 */
int nativeTaskPriority(int priority);

/**
 * @brief Minimum free stack ever observed for the calling task, in bytes (the
 *        FreeRTOS "high-water mark").
 *
 * Returns 0 where the platform cannot report it (Linux). Use it to size task
 * stacks on the target.
 */
unsigned int currentTaskStackHighWaterBytes();

/**
 * @brief Suspend the calling task for at least `milliseconds` (0: just yield).
 *
 * On an RTOS this goes through the kernel (vTaskDelay, OSTimeDly), so other
 * tasks run meanwhile; resolution is one tick.
 */
void sleepMilliseconds(unsigned int milliseconds);

} // namespace osal
} // namespace pva

#endif
