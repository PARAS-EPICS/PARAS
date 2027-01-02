// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file zephyr_host_shim.cpp
 * @brief TEST ONLY: pthread implementation of
 *        tools/zephyr_host_shim/zephyr/kernel.h.
 */
#include "zephyr/kernel.h"
#include "zephyr/device.h"
#include "zephyr/drivers/uart.h"

#include <poll.h>
#include <unistd.h>

#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

namespace {

/** @brief Monotonic milliseconds. */
int64_t nowMs()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

/** @brief Absolute CLOCK_MONOTONIC deadline `ms` from now. */
timespec deadlineIn(int64_t ms)
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    ts.tv_sec += ms / 1000;
    ts.tv_nsec += (ms % 1000) * 1000000;
    if(ts.tv_nsec >= 1000000000) { ts.tv_sec += 1; ts.tv_nsec -= 1000000000; }
    return ts;
}

/** @brief A condition variable that waits against CLOCK_MONOTONIC. */
void initMonotonicCond(pthread_cond_t* c)
{
    pthread_condattr_t a;
    pthread_condattr_init(&a);
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(c, &a);
    pthread_condattr_destroy(&a);
}

thread_local k_tid_t t_current = nullptr;
long g_liveStacks = 0;
pthread_mutex_t g_initLock = PTHREAD_MUTEX_INITIALIZER;

/**
 * @brief The pthread entry of a shim thread: run the Zephyr entry function.
 */
void* threadMain(void* arg)
{
    k_tid_t t = static_cast<k_tid_t>(arg);
    t_current = t;
    t->entry(t->p1, t->p2, t->p3);
    return nullptr;
}

} // namespace

extern "C" {

/** @brief Ticks since start (1 tick = 1 ms here). */
int64_t k_uptime_ticks(void) { return nowMs(); }
/** @brief Milliseconds since start. */
int64_t k_uptime_get(void) { return nowMs(); }

/** @brief Sleep for `timeout` (K_FOREVER: until interrupted). */
int32_t k_sleep(k_timeout_t timeout)
{
    if(timeout.ticks > 0)
    {
        timespec ts = { static_cast<time_t>(timeout.ticks / 1000),
                        static_cast<long>((timeout.ticks % 1000) * 1000000) };
        nanosleep(&ts, nullptr);
    }
    return 0;
}

/** @brief Give up the CPU. */
void k_yield(void) { sched_yield(); }

/** @brief Lock a spinlock (a pthread mutex here, created on first use). */
k_spinlock_key_t k_spin_lock(struct k_spinlock* l)
{
    pthread_mutex_lock(&g_initLock);
    if(!l->init) { pthread_mutex_init(&l->m, nullptr); l->init = 1; }
    pthread_mutex_unlock(&g_initLock);
    pthread_mutex_lock(&l->m);
    k_spinlock_key_t k = { 0 };
    return k;
}

/** @brief Unlock a spinlock. */
void k_spin_unlock(struct k_spinlock* l, k_spinlock_key_t) { pthread_mutex_unlock(&l->m); }

/** @brief A recursive mutex, as k_mutex. */
int k_mutex_init(struct k_mutex* m)
{
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&m->m, &a);
    pthread_mutexattr_destroy(&a);
    return 0;
}

/**
 * @brief Lock; K_NO_WAIT only tries.
 *
 * @return 0, or -EBUSY
 */
int k_mutex_lock(struct k_mutex* m, k_timeout_t timeout)
{
    if(timeout.ticks == 0)
        return pthread_mutex_trylock(&m->m) == 0 ? 0 : -EBUSY;
    pthread_mutex_lock(&m->m);
    return 0;
}

/**
 * @brief Unlock.
 *
 * @return 0, or -EPERM
 */
int k_mutex_unlock(struct k_mutex* m) { return pthread_mutex_unlock(&m->m) == 0 ? 0 : -EPERM; }

/** @brief A counting semaphore with `initial` count and `limit`. */
int k_sem_init(struct k_sem* s, unsigned initial, unsigned limit)
{
    pthread_mutex_init(&s->m, nullptr);
    initMonotonicCond(&s->c);
    s->count = initial;
    s->limit = limit;
    return 0;
}

/** @brief Give: count up to the limit and wake a waiter. */
void k_sem_give(struct k_sem* s)
{
    pthread_mutex_lock(&s->m);
    if(s->count < s->limit)
        ++s->count;
    pthread_cond_signal(&s->c);
    pthread_mutex_unlock(&s->m);
}

/**
 * @brief Host stand-in for Zephyr's k_sem_take (with K_NO_WAIT, K_FOREVER or a
 *        timeout), so the Zephyr OSAL can be tested on Linux.
 */
int k_sem_take(struct k_sem* s, k_timeout_t timeout)
{
    pthread_mutex_lock(&s->m);
    const timespec until = deadlineIn(timeout.ticks > 0 ? timeout.ticks : 0);
    while(s->count == 0)
    {
        if(timeout.ticks == 0) { pthread_mutex_unlock(&s->m); return -EBUSY; }
        if(timeout.ticks < 0)
            pthread_cond_wait(&s->c, &s->m);
        else if(pthread_cond_timedwait(&s->c, &s->m, &until) == ETIMEDOUT && s->count == 0)
        {
            pthread_mutex_unlock(&s->m);
            return -EAGAIN;
        }
    }
    --s->count;
    pthread_mutex_unlock(&s->m);
    return 0;
}

/** @brief Set the count to 0. */
void k_sem_reset(struct k_sem* s)
{
    pthread_mutex_lock(&s->m);
    s->count = 0;
    pthread_mutex_unlock(&s->m);
}

/** @brief An empty FIFO. */
void k_fifo_init(struct k_fifo* f)
{
    pthread_mutex_init(&f->m, nullptr);
    initMonotonicCond(&f->c);
    f->head = f->tail = nullptr;
}

/** @brief Append `data` (its first word is used as the link, as in Zephyr). */
void k_fifo_put(struct k_fifo* f, void* data)
{
    pthread_mutex_lock(&f->m);
    *static_cast<void**>(data) = nullptr;            /* reserved first word: link */
    if(f->tail != nullptr)
        *static_cast<void**>(f->tail) = data;
    else
        f->head = data;
    f->tail = data;
    pthread_cond_signal(&f->c);
    pthread_mutex_unlock(&f->m);
}

/** @brief Host stand-in for k_fifo_get. */
void* k_fifo_get(struct k_fifo* f, k_timeout_t timeout)
{
    pthread_mutex_lock(&f->m);
    while(f->head == nullptr && timeout.ticks != 0)
        pthread_cond_wait(&f->c, &f->m);
    void* item = f->head;
    if(item != nullptr)
    {
        f->head = *static_cast<void**>(item);
        if(f->head == nullptr)
            f->tail = nullptr;
    }
    pthread_mutex_unlock(&f->m);
    return item;
}

/**
 * @brief Create a thread running `entry(p1, p2, p3)`; started now when `delay`
 *        is K_NO_WAIT, else by k_thread_start().
 */
k_tid_t k_thread_create(struct k_thread* t, k_thread_stack_t*, size_t,
                        k_thread_entry_t entry, void* p1, void* p2, void* p3,
                        int, uint32_t, k_timeout_t delay)
{
    t->entry = entry; t->p1 = p1; t->p2 = p2; t->p3 = p3;
    t->started = 0;
    t->name[0] = '\0';
    if(delay.ticks == 0)
        k_thread_start(t);
    return t;
}

/** @brief Start a thread created with a delay. */
void k_thread_start(k_tid_t t)
{
    if(t->started)
        return;
    t->started = 1;
    pthread_create(&t->th, nullptr, threadMain, t);
}

/** @brief Wait for a thread to end. */
int k_thread_join(struct k_thread* t, k_timeout_t)
{
    return t->started && pthread_join(t->th, nullptr) == 0 ? 0 : -EINVAL;
}

/** @brief Set a thread's name. */
int k_thread_name_set(k_tid_t t, const char* name)
{
    strncpy(t->name, name, sizeof(t->name) - 1);
    t->name[sizeof(t->name) - 1] = '\0';
    return 0;
}

/** @brief The calling shim thread. */
k_tid_t k_current_get(void) { return t_current; }

/**
 * @brief Allocate a thread stack (counted, so tests can check stacks are
 *        freed).
 */
k_thread_stack_t* k_thread_stack_alloc(size_t size, int)
{
    __atomic_add_fetch(&g_liveStacks, 1, __ATOMIC_SEQ_CST);
    return static_cast<k_thread_stack_t*>(malloc(size));
}

/** @brief Free a thread stack. */
int k_thread_stack_free(k_thread_stack_t* stack)
{
    __atomic_sub_fetch(&g_liveStacks, 1, __ATOMIC_SEQ_CST);
    free(stack);
    return 0;
}

long zshim_live_stacks(void) { return __atomic_load_n(&g_liveStacks, __ATOMIC_SEQ_CST); }

const struct device zshim_console_device = { "stdin" };

/**
 * @brief The console UART: one character from stdin if there is one.
 *
 * @return 0 with a character, -1 when none
 */
int uart_poll_in(const struct device*, unsigned char* c)
{
    struct pollfd p = { 0, POLLIN, 0 };
    if(::poll(&p, 1, 0) <= 0 || (p.revents & POLLIN) == 0)
        return -1;
    return ::read(0, c, 1) == 1 ? 0 : -1;
}

} // extern "C"
