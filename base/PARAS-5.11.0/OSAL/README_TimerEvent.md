<p align="center"><img src="../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# OSAL Timer Event (initial implementation)

`ITimerEvent` is a waitable timer abstraction intended for the PARAS scanner.
It does not execute IOC or record-support code in a timer callback.

```cpp
pva::osal::ITimerEvent* timer = pva::osal::createTimerEvent();
timer->start(100, true);       // periodic, milliseconds
while(timer->wait()) {
    // signal the scanner worker that a deadline elapsed
}
timer->stop();
delete timer;
```

- `start(periodMs, false)` arms a one-shot timer.
- `start(periodMs, true)` arms a periodic timer.
- `wait()` returns `true` on expiration and `false` when cancelled by `stop()`.
- `stop()` wakes a thread blocked in `wait()`.
- One waiter per timer is supported.
- A zero period is rejected.
- Linux uses `std::chrono::steady_clock` and a condition variable.
- FreeRTOS uses a software timer and binary semaphore. It requires FreeRTOS
  software timers to be enabled and the timer service task to be running before
  the timer is started.

This is the OSAL primitive only. Scanner groups, record registration, overrun
policy, and IOC shutdown integration are intentionally separate follow-up work.
