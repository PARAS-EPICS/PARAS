/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_CALC_RECORD_SUPPORT_H
#define PARAS_CALC_RECORD_SUPPORT_H

/**
 * @file CalcRecordSupport.h
 * @brief calc, calcout, fanout, dfanout and seq records, as in EPICS.
 *
 * Their links (INPA..INPL, OUT, LNKn, DOLn, OUTA..) are read and written by the
 * IOC (IOC/PARASIOCLinks.cpp); record support only computes.
 *
 *   calc     VAL = CALC(A..L, VAL); value alarms (HIHI..LOLO) as ai.
 *   calcout  as calc, then decides whether OUT is written (OOPT: Every Time,
 *            On Change, When Zero, When Non-zero, Transition To Zero,
 *            Transition To Non-zero) and what (DOPT: Use CALC -> VAL,
 *            Use OCAL -> OCAL(A..L)), into OVAL; ODLY delays the write.
 *   fanout   processes LNK0..LNKF (SELM All / Specified / Mask, SELN, SELL).
 *   dfanout  writes VAL (from DOL with OMSL closed_loop) to OUTA..OUTP.
 *   seq      writes DO0..DOF (from DOL0..DOLF) to LNK0..LNKF, after DLY0..DLYF.
 * An invalid CALC or OCAL fails the record at initialization.
 */

#include "RecordSupport.h"

#include <string>

/**
 * @brief The calc and calcout records: evaluate CALC on the inputs A..L (and,
 *        for calcout, OCAL and the output options).
 */
class CalcRecordSupport : public RecordSupport
{
public:
    /** @brief calc (`output` false) or calcout (`output` true). */
    explicit CalcRecordSupport(bool output) : output_(output) {}
    long initRecord(PVRecord& record, int pass) override;
    long process(PVRecord& record, DeviceSupport* device, void* data) override;
    /**
     * @brief A client may write VAL; processing then recomputes it (as EPICS).
     */
    long write(PVRecord&, DeviceSupport*, void*) override { return 0; }

private:
    bool output_;   ///< calcout
};

/** @brief fanout, dfanout, seq: all their work is in their links. */
class LinkRecordSupport : public RecordSupport
{
public:
    /**
     * @brief Record support for the link-only types (fanout, dfanout, seq)
     *        named `type`.
     */
    explicit LinkRecordSupport(const std::string& type) : type_(type) {}
    long initRecord(PVRecord& record, int pass) override;
    long process(PVRecord& record, DeviceSupport* device, void* data) override;
    /**
     * @brief dfanout: a client writes VAL (supervisory) and it goes to OUTA..;
     *        fanout/seq: a write processes the record.
     */
    long write(PVRecord&, DeviceSupport*, void*) override { return 0; }

private:
    std::string type_;
};

#endif
