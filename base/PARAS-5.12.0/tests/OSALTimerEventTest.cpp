// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALTimerEventTest.cpp
 * @brief OSAL timer: a one-shot expires after about its delay, a periodic one
 *        fires repeatedly, and stop() wakes a task blocked in wait() (wait then
 *        returns false).
 */
#include "OSALTimerEvent.h"

#include <chrono>
#include <cstdio>
#include <thread>

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    pva::osal::ITimerEvent* timer = pva::osal::createTimerEvent();
    if(timer == 0)
    {
        std::fprintf(stderr, "OSALTimerEventTest: create failed\n");
        return 1;
    }

    if(!timer->start(40, false))
    {
        std::fprintf(stderr, "OSALTimerEventTest: one-shot start failed\n");
        delete timer;
        return 1;
    }
    const std::chrono::steady_clock::time_point begin =
        std::chrono::steady_clock::now();
    if(!timer->wait())
    {
        std::fprintf(stderr, "OSALTimerEventTest: one-shot wait failed\n");
        delete timer;
        return 1;
    }
    const long elapsed = static_cast<long>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - begin).count());
    if(elapsed < 25 || elapsed > 1000)
    {
        std::fprintf(stderr, "OSALTimerEventTest: unexpected delay %ld ms\n", elapsed);
        delete timer;
        return 1;
    }

    if(!timer->start(20, true) || !timer->wait() || !timer->wait())
    {
        std::fprintf(stderr, "OSALTimerEventTest: periodic wait failed\n");
        delete timer;
        return 1;
    }

    timer->stop();

    if(!timer->start(200, true))
    {
        std::fprintf(stderr, "OSALTimerEventTest: cancellation start failed\n");
        delete timer;
        return 1;
    }
    bool cancelledWaitResult = true;
    std::thread waiter([&]() { cancelledWaitResult = timer->wait(); });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    timer->stop();
    waiter.join();
    if(cancelledWaitResult)
    {
        std::fprintf(stderr, "OSALTimerEventTest: stop did not cancel blocked wait\n");
        delete timer;
        return 1;
    }
    delete timer;
    std::puts("OSALTimerEventTest: PASS");
    return 0;
}
