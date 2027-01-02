/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file OSALEvent.h
 * @brief OSAL event: a signal one task (or an interrupt handler) gives and
 *        another task waits for, with one API on every OS.
 */
#ifndef OSAL_EVENT_H_
#define OSAL_EVENT_H_

namespace pva {
namespace osal {

/*
 * Auto-reset wake-up event (binary semaphore semantics).
 *
 * signal() may be called from any thread, any number of times; signals that
 * arrive while nobody is waiting are coalesced into one pending wake-up.
 * wait() blocks until a signal is pending and then consumes it.
 *
 * The event carries no data. Callers keep their own state under their own
 * lock and re-check it after every wake-up, so a coalesced or early wake-up
 * is always harmless.
 */
/**
 * @brief The usual pattern between an interrupt (or another task) and a worker:
 *     producer:  store the data under a lock (or in an Atomic), then signal()
 *                (signalFromIsr() inside an interrupt handler)
 *     worker:    wait(), then read the data (for a wait with a timeout use
 *                paras::hal::Event, Hal.h)
 */
class IEvent
{
public:
    /**
     * @brief Frees the OS object.
     *
     * No task may be waiting on it.
     */
    virtual ~IEvent() {}

    /**
     * @brief Wake the waiting task (or the next one to wait).
     *
     * Signals given while nobody waits merge into one. From any task, never
     * from an interrupt handler (use signalFromIsr()).
     */
    virtual void signal() = 0;

    /**
     * @brief Same as signal(), from an interrupt service routine.
     *
     * The contract, on every port: it never blocks, never allocates and never
     * takes a mutex; a signal may be lost only before the event's first wait()
     * (uC/OS-III, below), so the waiting task must check its state before it
     * first waits, as IoScanService does. An ISR may otherwise use only
     * osal::Atomic (OSALAtomic.h), never a mutex.
     *
     *   FreeRTOS   xSemaphoreGiveFromISR, then a context switch on exit if a
     *              higher-priority task was woken. The ISR's priority must be
     *              at or below configMAX_SYSCALL_INTERRUPT_PRIORITY (a
     *              FreeRTOS rule for every ...FromISR call).
     *   uC/OS-III  OSSemPost, if not already posted. The BSP's ISR must wrap
     *              its handler in OSIntEnter()/OSIntExit(). The semaphore is
     *              created at the first wait(); a signal before that is
     *              dropped (the caller's own state still records it).
     *   RTEMS      rtems_semaphore_release on a simple binary semaphore,
     *              which RTEMS allows from an ISR.
     *   Zephyr     k_sem_give on a semaphore with limit 1 (ISR-safe); no
     *              signal is lost, the semaphore exists from creation.
     *   Linux      No interrupts: identical to signal(), for device threads
     *              and simulators. Not for POSIX signal handlers.
     */
    virtual void signalFromIsr() = 0;

    /**
     * @brief Wait until the event is signalled, then consume the signal.
     *
     * Waits forever; the caller re-checks its own state after waking.
     */
    virtual void wait() = 0;
};

/**
 * @brief Returns nullptr if the OS object cannot be created; callers must
 *        check.
 */
IEvent* createEvent();

} // namespace osal
} // namespace pva

#endif /* OSAL_EVENT_H_ */
