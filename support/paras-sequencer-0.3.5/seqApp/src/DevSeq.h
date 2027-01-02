/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PSEQ_DEV_SEQ_H
#define PSEQ_DEV_SEQ_H

/**
 * @file DevSeq.h
 * @brief "pseq" device support: the status records of a machine (design doc,
 *        "PV interface"). seqLoad makes them for every machine it loads, under
 *        the machine's status prefix ($(SEQ)\<machine>: by default):
 *
 *   STATE   stringin   current state; MAJOR/STATE alarm in a fault state (a
 *                      state named by on_disconnect, on_put_failure or
 *                      on_fault, or entered through one of them), MINOR/DISABLE
 *                      while disabled
 *   CMD     stringout  write a command ("Lock"); refused when the current
 *                      state does not accept it: the put fails with the
 *                      reason as its message ("Lock not allowed in OFF"),
 *                      which MSG shows too
 *   CMDS    waveform   commands the current state accepts (FTVL STRING)
 *   MSG     stringin   last message: refusals, fault reasons, log actions
 *   SINCE   stringin   local time of the last state change
 *   TYPE    stringin   "json \<file>": where the machine came from
 *   ENABLE  bo         Enabled / Disabled; writable, follows the machine
 *   TRANS   longin     transitions since start
 *   DISC    longin     PVs not connected
 *
 * Link: "@\<machine> \<FIELD>". The records are made by seqLoad; a database may
 * add more records on the same links (an alias, a second CMD with DESC).
 */

#include "DeviceSupport.h"

/**
 * @brief How the status records stay current: the machine runs on the engine
 *        task and reports to MachineStatus (SeqService.h), which keeps one I/O
 *        scan list per field.
 *
 * A change calls scanIoRequest() on that list, the records are SCAN "I/O Intr",
 * so they process and read() copies the new value. No record polls the machine.
 */
class DevSeq : public DeviceSupport
{
public:
    /** @brief The record type this instance serves. */
    enum Kind { Stringin, Stringout, Waveform, Bo, Longin };
    /** @brief Device support for record type `kind`. */
    explicit DevSeq(Kind kind) : kind_(kind) {}

    /**
     * @brief init(0) runs before the records are initialised, init(1) after
     *        iocInit's record initialisation: the sequencer starts its machines
     *        in init(1), when every record exists.
     */
    long init(int after) override;
    void* createPrivateData(PVRecord& record) override;
    void destroyPrivateData(void* data) override;
    long initRecord(PVRecord& record, void* privateData) override;
    long getIoIntInfo(int cmd, PVRecord& record, void* privateData, paras::IoScanList*& list) override;
    long read(PVRecord& record, void* privateData) override;
    long write(PVRecord& record, void* privateData) override;
    int deviceAlarm(void* privateData, const char*& status, std::string& message) const override;
    /**
     * @brief CMD: the refusal ("Lock not allowed in OFF"), as the failed put's
     *        message.
     */
    std::string writeError(void* privateData) const override;
    bool acceptsInputLink() const override { return !isOutput(); }
    bool acceptsOutputLink() const override { return isOutput(); }
    /**
     * @brief ENABLE (bo) follows the machine by I/O Intr: as in DevGateway, the
     *        IOC marks such a processing AsyncStart, which tells it from a put.
     */
    bool asynchronous(void* privateData) const override { (void)privateData; return kind_ == Bo; }
    /**
     * @brief For an asynchronous device support the IOC hands over a completion
     *        function; calling it ends the processing (as
     *        callbackRequestProcessCallback ends an asynchronous record's
     *        processing in EPICS).
     */
    void setCompletion(void* privateData, const std::function<void()>& done) override;

    /** @brief True for stringout and bo. */
    bool isOutput() const { return kind_ == Stringout || kind_ == Bo; }

private:
    Kind kind_;
};

/** @brief "\@cav-M1R1: STATE" -> machine and field; false with `error`. */
bool parseSeqLink(const std::string& text, std::string& machine, std::string& field, std::string& error);

#endif
