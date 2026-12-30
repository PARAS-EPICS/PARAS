// SPDX-License-Identifier: LicenseRef-PARAS
#include "DevBpmSoft.h"

long DevBpmSoft::initRecord(PVRecord& record, void* privateData)
{
    (void)record;
    (void)privateData;
    return 0;
}

long DevBpmSoft::read(PVRecord& record, void* privateData)
{
    /* A..D are already in the record (written by links). */
    (void)record;
    (void)privateData;
    return 0;
}
