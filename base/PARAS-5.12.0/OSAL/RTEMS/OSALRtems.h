/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef OSAL_RTEMS_H_
#define OSAL_RTEMS_H_

/**
 * @file OSALRtems.h
 * @brief Internal helpers shared by the RTEMS OSAL files (Classic API).
 *
 * Not part of the OSAL API; include only from the OSAL RTEMS source files.
 *
 * Unlike the uC/OS-III simulator, RTEMS blocks a task inside the kernel for
 * every wait (semaphores, sockets via libbsd, console reads), so blocking
 * calls are fine everywhere and no polling is needed.
 *
 * All PARAS tasks run at PARAS_RTEMS_TASK_PRIO, preemptible and time-sliced,
 * below the libbsd network stack threads.
 */

#include <rtems.h>
#include <stdint.h>

/* Priority of every PARAS task (RTEMS: 1 is highest, 255 lowest). Keep it
 * numerically above the libbsd network threads so the stack is never starved
 * by record processing. */
#ifndef PARAS_RTEMS_TASK_PRIO
#define PARAS_RTEMS_TASK_PRIO 120u
#endif

/* The range PARAS priorities 99 .. 0 map onto (OSALTask.h). Keep HIGHEST
 * numerically above the libbsd network threads, for the same reason. */
#ifndef PARAS_RTEMS_PRIO_HIGHEST
#define PARAS_RTEMS_PRIO_HIGHEST 100u
#endif
#ifndef PARAS_RTEMS_PRIO_LOWEST
#define PARAS_RTEMS_PRIO_LOWEST 200u
#endif

/* Default task stack in bytes when the caller passes 0. */
#ifndef PARAS_RTEMS_TASK_STACK_BYTES
#define PARAS_RTEMS_TASK_STACK_BYTES (32u * 1024u)
#endif

/* Smallest stack any PARAS task gets, whatever the caller asks for. With
 * libbsd a socket send runs the whole FreeBSD stack (sosend, tcp_output,
 * ip_output, the driver) on the calling task's stack, which is far deeper
 * than FreeRTOS+TCP, where a send only queues. Stack sizes chosen for
 * FreeRTOS (e.g. the 8 KiB monitor sender) overflow here. */
#ifndef PARAS_RTEMS_TASK_MIN_STACK_BYTES
#define PARAS_RTEMS_TASK_MIN_STACK_BYTES (32u * 1024u)
#endif

namespace pva {
namespace osal {
namespace rtemsos {

/** @brief Milliseconds to ticks, rounded up; at least one tick for ms > 0. */
inline rtems_interval msToTicks(unsigned int ms)
{
    if(ms == 0u)
        return 0u;
    const uint64_t tps = rtems_clock_get_ticks_per_second();
    const uint64_t ticks = (static_cast<uint64_t>(ms) * tps + 999u) / 1000u;
    return ticks == 0u ? 1u : static_cast<rtems_interval>(ticks);
}

/** @brief Classic object name from the first four characters of a string. */
inline rtems_name makeName(const char* text)
{
    char c[4] = { ' ', ' ', ' ', ' ' };
    for(int i = 0; i < 4 && text != 0 && text[i] != '\0'; ++i)
        c[i] = text[i];
    return rtems_build_name(c[0], c[1], c[2], c[3]);
}

/**
 * @brief Priority-inheritance mutex (Classic binary semaphore; the owner may
 *        obtain it again, so it also serves as a recursive mutex).
 *
 * RTEMS_ID_NONE on error.
 */
inline rtems_id createMutexSemaphore(const char* name)
{
    rtems_id id = RTEMS_ID_NONE;
    const rtems_status_code sc = rtems_semaphore_create(
        makeName(name), 1,
        RTEMS_BINARY_SEMAPHORE | RTEMS_PRIORITY | RTEMS_INHERIT_PRIORITY | RTEMS_LOCAL,
        0, &id);
    return sc == RTEMS_SUCCESSFUL ? id : RTEMS_ID_NONE;
}

/**
 * @brief Wake-up semaphore whose count saturates at 1 (signals coalesce).
 *
 * Releasable from an ISR. RTEMS_ID_NONE on error.
 */
inline rtems_id createWakeSemaphore(const char* name)
{
    rtems_id id = RTEMS_ID_NONE;
    const rtems_status_code sc = rtems_semaphore_create(
        makeName(name), 0,
        RTEMS_SIMPLE_BINARY_SEMAPHORE | RTEMS_PRIORITY | RTEMS_LOCAL,
        0, &id);
    return sc == RTEMS_SUCCESSFUL ? id : RTEMS_ID_NONE;
}

/**
 * @brief Delete the semaphore `id` if there is one, and set it to
 *        RTEMS_ID_NONE.
 */
inline void deleteSemaphore(rtems_id& id)
{
    if(id != RTEMS_ID_NONE)
    {
        rtems_semaphore_delete(id);
        id = RTEMS_ID_NONE;
    }
}

} // namespace rtemsos
} // namespace osal
} // namespace pva

#endif /* OSAL_RTEMS_H_ */
