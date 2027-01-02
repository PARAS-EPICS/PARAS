// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ScannerServiceTest.cpp
 * @brief Periodic scanner: two periods (30 and 70 ms) run about the expected
 *        number of times in 240 ms, and registering a name twice is refused.
 */
#include "Scanner/ScannerService.h"
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <chrono>
#include <thread>

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    paras::ScannerService scanner(10);
    std::atomic<unsigned int> fastCount(0);
    std::atomic<unsigned int> slowCount(0);

    if(!scanner.registerPeriodic("fast", 30, [&fastCount]() { ++fastCount; }))
        return 1;
    if(!scanner.registerPeriodic("slow", 70, [&slowCount]() { ++slowCount; }))
        return 2;
    if(scanner.registerPeriodic("fast", 20, [&fastCount]() { ++fastCount; }))
        return 3;
    if(!scanner.start())
        return 4;

    std::this_thread::sleep_for(std::chrono::milliseconds(240));
    scanner.stop();

    const unsigned int fast = fastCount.load();
    const unsigned int slow = slowCount.load();
    if(fast < 5 || fast > 12 || slow < 2 || slow > 6)
    {
        std::fprintf(stderr, "ScannerServiceTest: unexpected counts fast=%u slow=%u\n", fast, slow);
        return 5;
    }

    if(scanner.isRunning())
        return 6;
    if(!scanner.unregister("fast") || scanner.unregister("missing"))
        return 7;

    std::printf("ScannerServiceTest: PASS (fast=%u slow=%u)\n", fast, slow);
    return 0;
}
