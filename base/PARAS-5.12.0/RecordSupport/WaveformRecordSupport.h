/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file WaveformRecordSupport.h
 * @brief The waveform record: the device reads an array of FTVL (DOUBLE, LONG,
 *        STRING ...), at most NELM elements; NORD is the number it actually
 *        holds.
 */
#ifndef PARAS_WAVEFORM_RECORD_SUPPORT_H
#define PARAS_WAVEFORM_RECORD_SUPPORT_H
#include "RecordSupport.h"
/**
 * @brief The waveform record: an array of FTVL elements, at most NELM.
 *
 * Like an EPICS waveform it is an input: processing asks the device support to
 * read the array; a client put only sets the value until the next read.
 */
class WaveformRecordSupport : public RecordSupport
{
public:
    long initRecord(PVRecord& record, int pass) override;
    long process(PVRecord& record, DeviceSupport* deviceSupport, void* devicePrivate) override;
    long write(PVRecord& record, DeviceSupport* deviceSupport, void* devicePrivate) override;
};
#endif
