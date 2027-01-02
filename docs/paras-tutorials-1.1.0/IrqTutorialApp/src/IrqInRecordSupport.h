/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file IrqInRecordSupport.h
 * @brief Record type "irqin" (tutorial): an analog input that is updated by an
 *        interrupt and keeps interrupt statistics.
 */
#ifndef PARAS_IRQIN_RECORD_SUPPORT_H
#define PARAS_IRQIN_RECORD_SUPPORT_H

#include "RecordSupport.h"
#include "DBRecord.h"

/**
 * @brief Record type "irqin" (tutorial): an analog input that is updated by an
 *        interrupt and keeps interrupt statistics.
 *
 * PV structure: the standard NTScalar\<double> of ai records (value, alarm,
 * timeStamp, display, control, valueAlarm) plus
 *
 *     irq.count   int64    sequence number of the interrupt last processed
 *     irq.missed  int64    interrupts that were never processed, in total
 *     irq.rate    double   interrupts per second between the last two updates
 *
 * Because the extra fields are added to the normal NTScalar, clients such as
 * pvget, CS-Studio or Phoebus show the value as usual and can read irq.*.
 *
 * Processing: the device support fills value, irq.count and timeStamp; this
 * record support then computes irq.missed and irq.rate, evaluates the
 * HIHI/HIGH/LOW/LOLO limits as an ai does, and raises a MINOR alarm when
 * interrupts were missed and no limit alarm is active.
 */
class IrqInRecordSupport : public RecordSupport
{
public:
    long initRecord(PVRecord& record, int pass);
    long process(PVRecord& record, DeviceSupport* deviceSupport,
                 void* devicePrivate);
    /** @brief Input record: client writes are refused. */
    long write(PVRecord& record, DeviceSupport* deviceSupport,
               void* devicePrivate);

    /**
     * @brief Builds the PV structure of an irqin record; registered with
     *        PVRecordFactory::registerRecordType("irqin", ...).
     */
    static bool createRecord(const DBRecordDef& def, PVRecord& record);
};

#endif
