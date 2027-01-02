/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file kernel.h
 * @brief TEST ONLY: a host (Linux, pthreads) stand-in for the part of Zephyr's
 *        kernel API that OSAL/Zephyr uses, so the Zephyr OSAL backend's logic
 *        (task join and reaping, events, timer phase, socket shutdown
 *        emulation) can be tested on the CI host without a Zephyr toolchain:
 *
 *   make OS=LINUX test-zephyr-osal
 *
 * It is not Zephyr: priorities are ignored, the tick is 1 ms, and sockets
 * are the host's. It checks the OSAL's own logic; Zephyr's behaviour is
 * checked by running the image (OSAL/Zephyr/README_ZEPHYR.md).
 */
#ifndef PARAS_ZEPHYR_HOST_SHIM_KERNEL_H
#define PARAS_ZEPHYR_HOST_SHIM_KERNEL_H

#include <errno.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#define __ZEPHYR__ 1
#define CONFIG_THREAD_NAME 1
#define CONFIG_NUM_PREEMPT_PRIORITIES 32
#define K_LOWEST_APPLICATION_THREAD_PRIO (CONFIG_NUM_PREEMPT_PRIORITIES - 1)

#ifdef __cplusplus
extern "C" {
#endif

// ---- Time (1 tick = 1 ms) ----
/** @brief A timeout in ticks (1 ms); -1 forever. */
typedef struct { int64_t ticks; } k_timeout_t;      /* -1: forever */
#define K_FOREVER  ((k_timeout_t){ -1 })
#define K_NO_WAIT  ((k_timeout_t){ 0 })
/** @brief A timeout of `t` ticks. */
static inline k_timeout_t zshim_ticks(int64_t t) { k_timeout_t to; to.ticks = t; return to; }
#define K_TICKS(t) zshim_ticks((int64_t)(t))
/** @brief Milliseconds to ticks (1:1). */
static inline uint64_t k_ms_to_ticks_ceil64(uint64_t ms) { return ms; }
/** @brief Ticks to nanoseconds. */
static inline uint64_t k_ticks_to_ns_floor64(uint64_t t) { return t * 1000000u; }
int64_t k_uptime_ticks(void);
int64_t k_uptime_get(void);
int32_t k_sleep(k_timeout_t timeout);
void k_yield(void);

/* ---- Atomics ---- */
typedef long atomic_t;
#define ATOMIC_INIT(i) (i)
/** @brief Atomic load. */
static inline long atomic_get(const atomic_t* t) { return __atomic_load_n(t, __ATOMIC_SEQ_CST); }
/** @brief Atomic store; returns the old value. */
static inline long atomic_set(atomic_t* t, long v) { return __atomic_exchange_n(t, v, __ATOMIC_SEQ_CST); }
/**
 * @brief Atomic compare and swap.
 *
 * @return true when swapped
 */
static inline int atomic_cas(atomic_t* t, long oldv, long newv)
{
    return __atomic_compare_exchange_n(t, &oldv, newv, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}

/* ---- Spinlock ---- */
/** @brief A spinlock (a pthread mutex). */
struct k_spinlock { pthread_mutex_t m; int init; };
/** @brief The key k_spin_lock() returns (unused). */
typedef struct { int unused; } k_spinlock_key_t;
k_spinlock_key_t k_spin_lock(struct k_spinlock* l);
void k_spin_unlock(struct k_spinlock* l, k_spinlock_key_t key);

// ---- Mutex (recursive, as k_mutex) ----
/** @brief A recursive mutex. */
struct k_mutex { pthread_mutex_t m; };
int k_mutex_init(struct k_mutex* m);
int k_mutex_lock(struct k_mutex* m, k_timeout_t timeout);
int k_mutex_unlock(struct k_mutex* m);

/* ---- Semaphore ---- */
/** @brief A counting semaphore with a limit. */
struct k_sem { pthread_mutex_t m; pthread_cond_t c; unsigned count; unsigned limit; };
int k_sem_init(struct k_sem* s, unsigned initial, unsigned limit);
void k_sem_give(struct k_sem* s);
int k_sem_take(struct k_sem* s, k_timeout_t timeout);   /* 0, -EBUSY, -EAGAIN */
void k_sem_reset(struct k_sem* s);

// ---- FIFO (first word of each item reserved, as in Zephyr) ----
/** @brief A FIFO of items linked through their first word. */
struct k_fifo { pthread_mutex_t m; pthread_cond_t c; void* head; void* tail; };
void k_fifo_init(struct k_fifo* f);
void k_fifo_put(struct k_fifo* f, void* data);
void* k_fifo_get(struct k_fifo* f, k_timeout_t timeout);

/* ---- Threads ---- */
typedef char k_thread_stack_t;
typedef void (*k_thread_entry_t)(void*, void*, void*);
/** @brief A thread: pthread, entry point, arguments and name. */
struct k_thread
{
    pthread_t th;
    k_thread_entry_t entry;
    void* p1; void* p2; void* p3;
    int started;
    char name[32];
};
typedef struct k_thread* k_tid_t;
#define K_FP_REGS (1u << 1)
#define K_KERNEL_STACK_DEFINE(sym, size) k_thread_stack_t sym[size]
#define K_KERNEL_STACK_SIZEOF(sym) sizeof(sym)

k_tid_t k_thread_create(struct k_thread* t, k_thread_stack_t* stack, size_t size,
                        k_thread_entry_t entry, void* p1, void* p2, void* p3,
                        int prio, uint32_t options, k_timeout_t delay);
void k_thread_start(k_tid_t t);
int k_thread_join(struct k_thread* t, k_timeout_t timeout);
int k_thread_name_set(k_tid_t t, const char* name);
k_tid_t k_current_get(void);
k_thread_stack_t* k_thread_stack_alloc(size_t size, int flags);
int k_thread_stack_free(k_thread_stack_t* stack);

/**
 * @brief Test hooks: stacks allocated and not yet freed; threads ended but not
 *        joined.
 */
long zshim_live_stacks(void);

#ifdef __cplusplus
}
#endif

#endif
