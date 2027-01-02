// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file RegistryTest.cpp
 * @brief A minimal check of the registry: register a record support and a
 *        device support under a name, find them again, print OK or FAILED.
 */
#include <cstdio>

#include "PARASRegistry.h"
#include "RecordSupportRegistry.h"
#include "DeviceSupportRegistry.h"

/** @brief A stand-in record support (only its address is registered). */
class TestRecordSupport
{
};

/** @brief A stand-in device support. */
class TestDeviceSupport
{
};

int main()
{
    TestRecordSupport recordSupport;
    TestDeviceSupport deviceSupport;

    bool r1 =
        PARASRegistry::instance().add(
            "TestRecord",
            "ai",
            &recordSupport);

    bool r2 =
        PARASRegistry::instance().add(
            "TestDevice",
            "devAiSoft",
            &deviceSupport);

    std::printf("Record registration : %s\n",
                r1 ? "OK" : "FAILED");

    std::printf("Device registration : %s\n",
                r2 ? "OK" : "FAILED");

    void* r =
        PARASRegistry::instance().find(
            "TestRecord",
            "ai");

    void* d =
        PARASRegistry::instance().find(
            "TestDevice",
            "devAiSoft");

    std::printf("Record lookup : %s\n",
                r == &recordSupport ? "OK" : "FAILED");

    std::printf("Device lookup : %s\n",
                d == &deviceSupport ? "OK" : "FAILED");

    return 0;
}
