/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_OSAL_ATOMIC_H
#define PARAS_OSAL_ATOMIC_H
/**
 * @file OSALAtomic.h
 * @brief Atomic flags, counters and pointers shared between OSAL tasks.
 *
 * PARAS code built into an RTOS image uses pva::osal::Atomic\<T> instead of
 * std::atomic\<T>. It is std::atomic underneath, but it only accepts types
 * the CPU updates atomically by itself (bool, integers up to pointer size,
 * enums, pointers) and fails to compile on a target where those would need
 * a hidden lock. A 64-bit counter on a 32-bit target, for instance, would
 * make std::atomic call the C library's lock helpers (libatomic), which a
 * bare FreeRTOS or uC/OS-III image may not have and which is not an OSAL
 * mutex; use an OSAL mutex for those (as PVDatabase does for its 64-bit
 * counter).
 *
 * Interrupt handlers. Every Atomic\<T> is always lock-free (checked at
 * compile time for its exact type, below), and a lock-free atomic never
 * calls a helper that could block or take a lock, so it may be used from an
 * ISR. With IEvent::signalFromIsr() (OSALEvent.h) it is the only OSAL
 * primitive an ISR may use. Never replace one with a mutex.
 *
 * Only what PARAS uses: load, store, assignment, exchange,
 * compare_exchange_strong, increment. Memory order is sequentially
 * consistent throughout.
 */
#include <atomic>
#include <type_traits>

namespace pva {
namespace osal {

namespace detail {

/**
 * @brief ATOMIC_xxx_LOCK_FREE for a type: 2 means "always lock-free" on this
 *        target.
 *
 * Chosen by kind and size; pointers have their own macro.
 */
template<typename T, bool isPointer = std::is_pointer<T>::value, std::size_t size = sizeof(T)>
struct LockFree { static const int value = 0; };
template<typename T> struct LockFree<T, true, sizeof(void*)> { static const int value = ATOMIC_POINTER_LOCK_FREE; };
template<typename T> struct LockFree<T, false, 1> { static const int value = ATOMIC_CHAR_LOCK_FREE; };
template<typename T> struct LockFree<T, false, 2> { static const int value = ATOMIC_SHORT_LOCK_FREE; };
template<typename T> struct LockFree<T, false, 4>
{
    static const int value = sizeof(int) == 4 ? ATOMIC_INT_LOCK_FREE : ATOMIC_LONG_LOCK_FREE;
};
template<typename T> struct LockFree<T, false, 8>
{
    static const int value = sizeof(long) == 8 ? ATOMIC_LONG_LOCK_FREE : ATOMIC_LLONG_LOCK_FREE;
};
template<> struct LockFree<bool, false, sizeof(bool)> { static const int value = ATOMIC_BOOL_LOCK_FREE; };

} // namespace detail

template<typename T>
/**
 * @brief Typical uses:
 *     pva::osal::Atomic\<bool> stop_;          // a flag set by one task, read by another
 *     pva::osal::Atomic\<uint32_t> irqs_;      // a counter incremented in an ISR
 *     ++irqs_;  uint32_t n = irqs_.load();  stop_.store(true);
 */
class Atomic
{
    static_assert(std::is_integral<T>::value || std::is_enum<T>::value || std::is_pointer<T>::value,
                  "osal::Atomic holds a bool, an integer, an enum or a pointer");
    static_assert(sizeof(T) <= sizeof(void*),
                  "osal::Atomic: wider than a pointer is not lock-free on 32-bit targets; use an OSAL mutex");
    static_assert(detail::LockFree<T>::value == 2,
                  "osal::Atomic: this type is not always lock-free on this target, so it is not safe in an "
                  "interrupt handler; use an OSAL mutex (task context only)");

public:
    Atomic() : value_(T()) {}
    explicit Atomic(T initial) : value_(initial) {}

    T load() const { return value_.load(); }
    void store(T v) { value_.store(v); }
    T exchange(T v) { return value_.exchange(v); }
    bool compare_exchange_strong(T& expected, T desired) { return value_.compare_exchange_strong(expected, desired); }

    Atomic& operator=(T v)
    {
        value_.store(v);
        return *this;
    }
    operator T() const { return value_.load(); }

    /** @brief Counters (integers only). */
    T operator++() { return ++value_; }
    T operator++(int) { return value_++; }
    T operator--() { return --value_; }

private:
    Atomic(const Atomic&);
    Atomic& operator=(const Atomic&);
    std::atomic<T> value_;
};

} // namespace osal
} // namespace pva

#endif
