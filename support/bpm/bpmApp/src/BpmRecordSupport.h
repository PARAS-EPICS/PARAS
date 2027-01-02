/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file BpmRecordSupport.h
 * @brief Record support for the bpm record type: how one processing turns four
 *        button amplitudes into a beam position, with its alarms.
 */
#ifndef BPM_RECORD_SUPPORT_H
#define BPM_RECORD_SUPPORT_H

#include "RecordSupport.h"
#include "DBRecord.h"

/*
 * Record type "bpm": a four-button beam position monitor.
 *
 *          A (top right)   B (top left)
 *          D (bottom right) C (bottom left)      seen along the beam
 *
 * The device support delivers the four button amplitudes A, B, C, D. The
 * record computes, by difference over sum:
 *
 *     SUM = A + B + C + D
 *     X   = KX * ((A + D) - (B + C)) / SUM - XOFF        [EGU, default mm]
 *     Y   = KY * ((A + B) - (C + D)) / SUM - YOFF
 *     Q   =      ((A + C) - (B + D)) / SUM               (skew term, no unit)
 *
 * VAL is X, so the record is an NTScalar<double> like an ai: every PVA
 * client shows it, CA reads VAL, and HIHI/HIGH/LOW/LOLO work on X as for an
 * ai. The other results are in an extra structure (PVA) and in the record's
 * fields (links, and CA through soft ai records):
 *
 *     bpm.a bpm.b bpm.c bpm.d    double   button amplitudes
 *     bpm.x bpm.y bpm.sum bpm.q  double   results
 *     bpm.valid                  boolean  false while there is no beam
 *
 * Fields (in the .db; defaults in brackets):
 *     KX, KY [10]      sensitivity, EGU per unit of difference over sum
 *     XOFF, YOFF [0]   offsets subtracted from X and Y (mechanical/electrical centre)
 *     SMIN [0]         SUM below this means no beam: X and Y keep their last
 *                      value, bpm.valid goes false, alarm NBSV
 *     NBSV [MAJOR]     severity of "no beam"
 *     XLIM, YLIM [0]   orbit window |X| <= XLIM, |Y| <= YLIM (0: no check)
 *     PLSV [MINOR]     severity of "outside the window"
 *     A, B, C, D       written by the device support (or by links for
 *                      DTYP "Soft Channel")
 *     X, Y, SUM, Q, VALID  written by the record; readable through links
 *
 * Alarms, most severe wins: the ai limits on X, then no beam / window, then
 * the device's own alarm (applied by the IOC afterwards).
 */
/**
 * @brief RecordSupport is the base class for the behaviour of a record type (EPICS
 * "record support", the rset of an xxxRecord.c). The IOC calls:
 *   initRecord(record, pass)  twice at iocInit, pass 0 then pass 1 (as EPICS
 *                             init_record), after the device support's own
 *                             initRecord
 *   process(record, ...)      each time the record is processed: by its SCAN,
 *                             by an I/O interrupt, by a forward link or a put
 *   write(record, ...)        when a client writes VAL (a put); returning -1
 *                             refuses the put
 * The PVRecord passed in is one record: its name, its .db fields and its
 * pvAccess value tree (record.value). deviceSupport/devicePrivate are the
 * DTYP's device support and that record's private data.
 */
class BpmRecordSupport : public RecordSupport
{
public:
    long initRecord(PVRecord& record, int pass);
    long process(PVRecord& record, DeviceSupport* deviceSupport, void* devicePrivate);
    /** @brief A bpm is an input: client writes to VAL are refused. */
    long write(PVRecord& record, DeviceSupport* deviceSupport, void* devicePrivate);

    /**
     * @brief Builds the PV structure; registered by module.recordType("bpm",
     *        ...).
     */
    static bool createRecord(const DBRecordDef& def, PVRecord& record);
};

#endif
