// SPDX-License-Identifier: LicenseRef-PARAS
#include "DevAiTest.h"
#include "PVRecord.h"

#include <cstdio>
#include "../PVA/PVALog.h"

long DevAiTest::initRecord(PVRecord& record, void* privateData)
{
    PVA_LOG(LogLevel::DEBUG,"DevAiTest selected for record '%s'", record.name.c_str());
    return DevAiSoft::initRecord(record, privateData);
}
