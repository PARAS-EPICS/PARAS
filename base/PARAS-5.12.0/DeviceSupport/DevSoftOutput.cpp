// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevSoftOutput.cpp
 * @brief Soft output: the record value is authoritative; no readback copy is
 *        needed.
 *
 * Implements DevSoftOutput.h.
 */
#include "DevSoftOutput.h"
#include "PVRecord.h"
long DevSoftOutput::initRecord(PVRecord& record, void* privateData)
{
    (void)privateData;
    return record.type.root() ? 0 : -1;
}
long DevSoftOutput::write(PVRecord& record, void* privateData)
{
    (void)record; (void)privateData;
    /* The soft output has no external hardware state to update. */
    return 0;
}
