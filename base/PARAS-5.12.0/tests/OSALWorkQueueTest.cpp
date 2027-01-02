// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALWorkQueueTest.cpp
 * @brief OSAL work queue: bounded queue, the worker wakes for new jobs, and on
 *        shutdown all accepted jobs run before the worker is joined.
 */
#include "../OSAL/OSALWorkQueue.h"
#include "../OSAL/OSALEvent.h"
#include "../OSAL/OSALTask.h"

#include <atomic>
#include <cstdio>

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    pva::osal::IEvent* entered = pva::osal::createEvent();
    pva::osal::IEvent* release = pva::osal::createEvent();
    pva::osal::IWorkQueue* queue = pva::osal::createWorkQueue(1, 1, "WQTest", 0);
    if(entered == 0 || release == 0 || queue == 0 || !queue->start())
        return 2;

    std::atomic<unsigned int> completed(0);
    const bool first = queue->submit([&]() {
        entered->signal();
        release->wait();
        ++completed;
    });
    if(!first) return 3;

    entered->wait();                 // worker is now occupied by the first job
    const bool second = queue->submit([&]() { ++completed; });
    const bool overflowAccepted = queue->submit([&]() { ++completed; });

    release->signal();
    queue->shutdown();               // accepted work must drain before exit
    queue->join();

    const bool pass = second && !overflowAccepted && completed.load() == 2;
    std::printf("OSALWorkQueueTest: %s (bounded queue, wake-up, drain, join)\n",
                pass ? "PASS" : "FAIL");
    delete queue;
    delete release;
    delete entered;
    return pass ? 0 : 1;
}
