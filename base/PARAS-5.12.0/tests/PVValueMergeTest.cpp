// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVValueMergeTest.cpp
 * @brief PVValue::mergeFrom: fields in the partial value replace those in the
 *        original (an array wholesale); fields not in it are kept unchanged.
 */
#include "PVA/PVValue.h"
#include <cassert>
#include <cstdio>
/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    PVValue original;
    original.setDoubleArray("samples", std::vector<double>{1.0, 2.5, 3.75});
    original.setInt64("sensor.count", 9000000000LL);
    original.setString("sensor.label", "chamber-3");
    original.setBool("sensor.ready", true);
    original.setInt32("status", 1);
    PVValue partial;
    partial.setDoubleArray("samples", std::vector<double>{80.0, 70.0, 60.0});
    original.mergeFrom(partial);
    const PVValue::Node* samples = original.find("samples");
    const PVValue::Node* count = original.find("sensor.count");
    const PVValue::Node* label = original.find("sensor.label");
    const PVValue::Node* ready = original.find("sensor.ready");
    const PVValue::Node* status = original.find("status");
    assert(samples && samples->kind == PVValue::Kind::DoubleArray && samples->doubleArrayValue.size() == 3);
    assert(samples->doubleArrayValue[0] == 80.0 && samples->doubleArrayValue[2] == 60.0);
    assert(count && count->int64Value == 9000000000LL);
    assert(label && label->stringValue == "chamber-3");
    assert(ready && ready->boolValue);
    assert(status && status->int32Value == 1);
    std::puts("PVValueMergeTest: PASS");
    return 0;
}
