/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_DEV_DRIVER_H
#define PARAS_DEV_DRIVER_H
/**
 * @file DevDriver.h
 * @brief Device support DTYP "Driver": records for the parameters of any
 *        paras::Driver (Driver.h, docs/HAL.md).
 *
 * Link (INP or OUT):  "@\<driver> \<PARAM>"
 *
 *   record     parameter        reads / writes
 *   ai         int32            RVAL, converted by the record (LINR, ESLO...)
 *              float64          VAL directly
 *   ao         int32 / float64  RVAL (converted by the record) / VAL
 *   bi, bo     int32            0 / non-zero
 *   longin     int32, float64   VAL
 *   longout    int32            VAL
 *   mbbi, mbbo int32            RVAL (states from the record's xxVL fields)
 *   stringin   any              VAL as text
 *   stringout  string           VAL
 *   waveform   int32[], float64[]  VAL (FTVL DOUBLE), at most NELM elements
 *
 * Inputs get the parameter's time stamp and alarm; use SCAN "I/O Intr" to
 * process on every change the driver publishes. Outputs start from the
 * parameter's value (bumpless) and are refused at start if the parameter is
 * read-only.
 */
#include "DeviceSupport.h"

/**
 * @brief Device support DTYP "Driver": a record reads or writes one parameter
 *        of a driver instance (INP/OUT "\@driver param").
 */
class DevDriver : public DeviceSupport
{
public:
    /** @brief The record type this instance serves. */
    enum Kind { Ai, Ao, Bi, Bo, Longin, Longout, Mbbi, Mbbo, Stringin, Stringout, Waveform, Aao };
    /** @brief Device support for record type `kind`. */
    explicit DevDriver(Kind kind) : kind_(kind) {}

    long init(int after) override;
    void* createPrivateData(PVRecord& record) override;
    void destroyPrivateData(void* data) override;
    long initRecord(PVRecord& record, void* privateData) override;
    long getIoIntInfo(int cmd, PVRecord& record, void* privateData, paras::IoScanList*& list) override;
    long read(PVRecord& record, void* privateData) override;
    long write(PVRecord& record, void* privateData) override;
    int deviceAlarm(void* privateData, const char*& status, std::string& message) const override;
    /** @brief Input records take the parameter's time stamp. */
    bool providesTimeStamp() const override { return !isOutput(); }
    /** @brief Input records take an INP link. */
    bool acceptsInputLink() const override { return !isOutput(); }
    /** @brief Output records take an OUT link. */
    bool acceptsOutputLink() const override { return isOutput(); }

private:
    /** @brief True for the output record types. */
    bool isOutput() const
    {
        return kind_ == Ao || kind_ == Bo || kind_ == Longout || kind_ == Mbbo || kind_ == Stringout || kind_ == Aao;
    }
    Kind kind_;
};

#endif
