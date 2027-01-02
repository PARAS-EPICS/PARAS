// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevAiTest.cpp
 * @brief DevAiTest: Soft Channel ai support that also logs (at DEBUG) which
 *        records selected it.
 *
 * Used by the tests to check device selection.
 */
#include "DevAiTest.h"
#include "PVRecord.h"

#include <cstdio>
#include "../PVA/PVALog.h"

long DevAiTest::initRecord(PVRecord& record, void* privateData)
{
    PVA_LOG(LogLevel::DEBUG,"DevAiTest selected for record '%s'", record.name.c_str());
    return DevAiSoft::initRecord(record, privateData);
}
