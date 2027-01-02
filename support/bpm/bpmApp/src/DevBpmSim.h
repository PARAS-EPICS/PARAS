/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DevBpmSim.h
 * @brief "BPM Sim": simulated BPM electronics for the bpm record.
 */
#ifndef DEV_BPM_SIM_H
#define DEV_BPM_SIM_H

#include "DeviceSupport.h"

/*
 * Device support "BPM Sim" for the bpm record: simulated BPM electronics.
 *
 *   record(bpm, "$(P):BPM") {
 *       field(DTYP, "BPM Sim")
 *       field(INP,  "@rate=10 k=10 noise=0.001")
 *       field(SCAN, "I/O Intr")
 *   }
 *
 * Like real electronics it has its own acquisition clock: one task per record
 * produces a sample `rate` times a second (the "trigger"), time-stamps it and
 * calls paras::scanIoRequest(). The IOC then processes the record on its I/O
 * scan task and read() turns the sample into button amplitudes:
 *
 *     u = x / k,  v = y / k     (k: the electronics' true sensitivity, mm)
 *     A = I/4 (1 + u + v)   B = I/4 (1 - u + v)
 *     C = I/4 (1 - u - v)   D = I/4 (1 + u - v)      each * (1 + noise * n)
 *
 * so difference over sum with KX = KY = k gives back x and y exactly
 * (a real pickup is non-linear; see the guide).
 *
 * The beam is set through fields of the record, which other records write
 * with output links (see bpm.db):
 *     SIMX, SIMY [0]  beam position, mm
 *     SIMI [40000]    beam intensity as button sum, ADC counts (0: no beam)
 *     SIMA [0.05]     amplitude of a slow orbit oscillation, mm (0.5 Hz)
 *     SIMF [0]        1: electronics fault -> INVALID / COMM alarm
 *
 * INP options: rate (Hz, 1..1000), k (mm), noise (relative, per button).
 * Uses only the OSAL, so it runs on every PARAS platform.
 */
/**
 * @brief What each function is for (the IOC calls them):
 *   createPrivateData / destroyPrivateData  one SimChannel per record, made
 *                        when the record is created and freed at IOC exit
 *   initRecord           parse INP, start the acquisition task
 *   getIoIntInfo         SCAN "I/O Intr": which scan list the record joins
 *   read                 turn the latest sample into A, B, C, D
 *   deviceAlarm          the device's own alarm (COMM when SIMF=1)
 *   acceptsInputLink     INP is ours to interpret ("\@rate=..."), not a link
 *   providesTimeStamp    read() sets timeStamp; the IOC must not overwrite it
 */
class DevBpmSim : public DeviceSupport
{
public:
    void* createPrivateData(PVRecord& record);
    void destroyPrivateData(void* data);
    long initRecord(PVRecord& record, void* privateData);
    long getIoIntInfo(int cmd, PVRecord& record, void* privateData,
                      paras::IoScanList*& list);
    long read(PVRecord& record, void* privateData);
    int deviceAlarm(void* privateData, const char*& status, std::string& message) const;
    bool acceptsInputLink() const { return true; }
    bool providesTimeStamp() const { return true; }
};

#endif
