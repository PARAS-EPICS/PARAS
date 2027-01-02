// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevBpmSoft.cpp
 * @brief "Soft Channel" device support for the bpm record: nothing to
 *        initialise and nothing to read.
 *
 * Other records write A, B, C, D into the bpm record with output links before
 * it processes; this class only lets the record process.
 */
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
