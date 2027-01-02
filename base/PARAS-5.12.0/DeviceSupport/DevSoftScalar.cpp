// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevSoftScalar.cpp
 * @brief "Soft Channel" for scalar records: no hardware.
 *
 * Implements DevSoftScalar.h.
 */
#include "DevSoftScalar.h"
#include "PVRecord.h"

/**
 * @brief Soft-channel scalar records store their value directly in PVRecord.
 *
 * Keeping a second PVValue in device-private memory caused full-record copies
 * on every process and was particularly expensive for structured/array-valued
 * records. Real I/O device supports maintain their own private state as needed.
 */
long DevSoftScalar::initRecord(PVRecord& record, void* data)
{
    (void)data;
    return record.type.root() ? 0 : -1;
}

long DevSoftScalar::read(PVRecord& record, void* data)
{
    (void)record; (void)data;
    return 0;
}

long DevSoftScalar::write(PVRecord& record, void* data)
{
    (void)record; (void)data;
    return 0;
}

long DevSoftScalar::syncPrivateState(PVRecord& record, void* data)
{
    (void)record; (void)data;
    return 0;
}

void* DevSoftScalar::createPrivateData(PVRecord& record)
{
    (void)record;
    return 0;
}

/** @brief No per-record data to free. */
void DevSoftScalar::destroyPrivateData(void* data)
{
    (void)data;
}
