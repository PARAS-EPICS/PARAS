/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_DEV_MODBUS_H
#define PARAS_DEV_MODBUS_H

/**
 * @file DevModbus.h
 * @brief "Modbus TCP" device support: ai, ao, bi, bo, longin, longout, mbbi,
 *        mbbo, mbbiDirect, mbboDirect talking to any Modbus TCP device (PLC,
 *        power supply, meter, gateway).
 *
 * Link syntax: DeviceSupport/ModbusProtocol.h, guide: docs/MODBUS.md.
 *
 *   record(ai, "PS1:CURRENT") {
 *       field(DTYP, "Modbus TCP")
 *       field(INP,  "@192.168.1.20 unit=1 table=IR addr=0 type=FLOAT32 poll=200")
 *       field(SCAN, "I/O Intr")
 *   }
 *
 * Inputs read the latest data polled by the connection task (never the
 * network), so any SCAN works; "I/O Intr" processes on change. Outputs
 * write when they process and wait for the device's answer (bounded by the
 * link timeout); at initialization they read the device once, so the
 * record starts from the device's setpoint (bumpless start).
 *
 * Alarms (deviceAlarm()): INVALID/COMM when the device is not connected or
 * does not answer; INVALID/READ (inputs) or INVALID/WRITE (outputs) on a
 * Modbus exception, with the exception in alarm.message; INVALID/UDF until
 * the first successful read.
 */

#include "DeviceSupport.h"

/**
 * @brief Device support "Modbus": records read and write Modbus/TCP devices
 *        through shared connections and poll blocks (docs/MODBUS.md).
 */
class DevModbus : public DeviceSupport
{
public:
    /** @brief The record type this instance serves. */
    enum Kind { Ai, Ao, Bi, Bo, Longin, Longout, Mbbi, Mbbo, MbbiDirect, MbboDirect };
    /** @brief Device support for record type `kind`. */
    explicit DevModbus(Kind kind) : kind_(kind) {}

    long init(int after) override;
    void* createPrivateData(PVRecord& record) override;
    void destroyPrivateData(void* data) override;
    long initRecord(PVRecord& record, void* privateData) override;
    long getIoIntInfo(int cmd, PVRecord& record, void* privateData,
                      paras::IoScanList*& list) override;
    long read(PVRecord& record, void* privateData) override;
    long write(PVRecord& record, void* privateData) override;
    int deviceAlarm(void* privateData, const char*& status, std::string& message) const override;
    bool acceptsInputLink() const override;
    bool acceptsOutputLink() const override;

    bool isOutput() const;

private:
    Kind kind_;
};

#endif
