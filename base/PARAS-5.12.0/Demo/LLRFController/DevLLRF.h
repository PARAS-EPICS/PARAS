/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_DEV_LLRF_H
#define PARAS_DEV_LLRF_H
/**
 * @file DevLLRF.h
 * @brief Device support DTYP "LLRF" (PARAS tutorial part 3, README.md): records
 *        for an LLRF controller through its driver (LLRFDriver.h).
 *
 * Link (INP or OUT):  "@\<device> \<what> [group=\<group>]"
 *   \<device>   sim, sim:\<name>, or a board's driver name
 *   \<what>     reg=\<REGISTER>          a register (LLRFDriver.h names)
 *              wave=\<channel>          pickup, forward, reflected, reference
 *              diag=\<DIAGNOSTIC>       measurements of the IOC itself (below)
 *   group      for SCAN "I/O Intr" records: which notification processes it
 *              acq     every frame (100 Hz)
 *              wave    every WAVE_DIVIDER-th frame (default 10: 10 Hz)
 *              status  every 10th frame (10 Hz)
 *
 * Records: ai, ao, bi, bo, longin, longout, waveform (input, FTVL DOUBLE)
 * and ndarray (FTVL SHORT, NTNDArray over PVA). Registers arrive raw: ai/ao
 * scale them with LINR "SLOPE" and ESLO (0.001 for milli-units), as EPICS
 * analog records do. Outputs read their register at start (bumpless).
 *
 * How a frame reaches the records:
 *   1. interrupt   the driver calls onInterrupt() (ISR context): it stores
 *                  the frame's sequence and time in osal::Atomic\<uint32_t>s
 *                  and signals the acquisition task with signalFromIsr()
 *   2. task        the acquisition task (kPriorityAcquisition) copies the
 *                  frame and registers once, for every record, and requests
 *                  the scan lists
 *   3. records     the IOC's I/O-scan tasks process them at their PRIO
 *                  (HIGH for acq and wave, LOW for status in the tutorial)
 *   4. clients     CA/PVA send the updates at network priority, below
 *
 * Diagnostics (diag=), microseconds since the frame's interrupt:
 *   LAT_IRQ_TASK[_MAX]  acquisition task running
 *   LAT_SCAN[_MAX]      first acq record processed
 *   LAT_WAVE[_MAX]      last wave record of the frame processed
 *   LAT_HIST            waveform: frames per 100 us bin of LAT_SCAN (50 bins,
 *                       the last one is ">= 4.9 ms")
 *   LAT_RESET           bo: clears the maxima and the histogram
 *   FRAMES, MISSED_IRQ  frames taken; interrupts the task did not see
 *                       (it was still busy with the previous frame)
 *   WAVE_DIVIDER        longout/longin: publish waveforms every N-th frame
 *
 * Time stamps: records with a group get the frame's time (interrupt time
 * in wall-clock terms); other records the time of their processing.
 */
#include "DeviceSupport.h"

#include <string>

/**
 * @brief Device support DTYP "LLRF": records read and write a simulated (or
 *        network) LLRF controller's registers, waveforms and diagnostics.
 */
class DevLLRF : public DeviceSupport
{
public:
    /** @brief The record type this instance serves. */
    enum Kind { Ai, Ao, Bi, Bo, Longin, Longout, Waveform, NDArray };
    /** @brief Device support for record type `kind`. */
    explicit DevLLRF(Kind kind) : kind_(kind) {}

    long init(int after) override;
    void* createPrivateData(PVRecord& record) override;
    void destroyPrivateData(void* data) override;
    long initRecord(PVRecord& record, void* privateData) override;
    long getIoIntInfo(int cmd, PVRecord& record, void* privateData,
                      paras::IoScanList*& list) override;
    long read(PVRecord& record, void* privateData) override;
    long write(PVRecord& record, void* privateData) override;
    int deviceAlarm(void* privateData, const char*& status, std::string& message) const override;
    /** @brief Records take the frame's time stamp. */
    bool providesTimeStamp() const override { return true; }
    /** @brief Input records take an INP link. */
    bool acceptsInputLink() const override { return !isOutput(); }
    /** @brief Output records take an OUT link. */
    bool acceptsOutputLink() const override { return isOutput(); }

private:
    /** @brief True for ao, bo and longout. */
    bool isOutput() const { return kind_ == Ao || kind_ == Bo || kind_ == Longout; }
    Kind kind_;
};

#endif
