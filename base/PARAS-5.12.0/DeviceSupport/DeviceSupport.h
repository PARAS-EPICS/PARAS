/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DeviceSupport.h
 * @brief DeviceSupport: the base class of every device support (the EPICS
 *        dset), the code behind a record's DTYP that reads and writes the
 *        hardware.
 */
#ifndef PARAS_DEVICE_SUPPORT_H
#define PARAS_DEVICE_SUPPORT_H

#include <functional>
#include <string>

class PVRecord;
namespace paras { class IoScanList; }

/*
 * Device support: the PARAS equivalent of an EPICS DSET.
 *
 * One instance serves every record bound to it (via the record type + DTYP
 * mapping loaded from the DBD), so per-record state belongs in the private
 * data created by createPrivateData(), never in member variables.
 *
 * All record hooks are called with the record's lock held. Return 0 for
 * success and non-zero for failure, as in EPICS.
 */
/**
 * @brief Return value of read() for records with a raw value (ai, mbbi,
 *        mbbiDirect): the device stored the raw reading in the record's RVAL
 *        field and the record converts it (EPICS read_ai returning 0).
 *
 * Returning 0 means the device set the value itself, no conversion (EPICS
 * read_ai returning 2); this is what every PARAS device support did before raw
 * values existed.
 */
const long kDeviceReadRaw = 1;

/**
 * @brief Asynchronous device support (EPICS PACT, "processing active").
 *
 * A device whose I/O can take long (a message-based instrument) keeps the
 * IOC's scan task free like this:
 *
 *  1. At start the IOC asks asynchronous(); if true it hands the device a
 *     completion callback once (setCompletion).
 *  2. When the IOC processes the record from a scan, event, I/O Intr or
 *     link, record.asyncPhase is AsyncStart. read()/write() may then start
 *     the I/O elsewhere (its own task) and return kDevicePending. The IOC marks
 *     the record active: nothing is stamped or posted, output and forward
 *     links wait, and further scans of the record are skipped (overrun).
 *  3. When the I/O is done the device calls the completion (from any task,
 *     once). The IOC processes the record again with asyncPhase
 *     AsyncComplete; read()/write() now return the result as a synchronous
 *     device would, and the IOC stamps, posts and follows the links.
 *
 * Puts and DOL writes have asyncPhase AsyncNone: the device does its I/O
 * there and then, so the caller gets the real result.
 */
const long kDevicePending = 2;

/**
 * @brief The base class of every device support (the EPICS dset): the code
 *        selected by a record's DTYP that connects it to hardware, a driver or
 *        another source.
 *
 * The IOC calls init(), createPrivateData() and initRecord() at iocInit, then
 * read() or write() at each processing. Implementations are registered by
 * record type and DTYP (DeviceSupportRegistry).
 */
class DeviceSupport
{
public:
    /**
     * @brief Device supports live as long as the process; deleted through this
     *        class.
     */
    virtual ~DeviceSupport() {}

    /**
     * @brief DSET init(after): called once per implementation by IOC
     *        initialization, as in EPICS: with after == 0 before any record is
     *        initialized, and with after == 1 once every record has been
     *        initialized.
     *
     * Use it for one-time hardware or driver setup.
     */
    virtual long init(int after)
    {
        (void)after;
        return 0;
    }

    /**
     * @brief DSET init_record(): once per record, after record support init.
     */
    virtual long initRecord(PVRecord& record, void* privateData) = 0;

    /**
     * @brief DSET get_ioint_info(), used by records with SCAN "I/O Intr". cmd
     *        == 0: the record is being added to I/O event scanning; set `list`
     *        to the scan list (usually one per hardware channel or interrupt
     *        source, created once and kept by the device support).
     *
     * The device later calls paras::scanIoRequest(list), or
     * scanIoRequestFromIsr() from an interrupt handler, to process every record
     * on that list. cmd == 1: the record is being removed. Return 0 on success.
     * The default refuses, so a record with SCAN "I/O Intr" on device support
     * without interrupt support fails at initialization instead of never
     * processing.
     */
    virtual long getIoIntInfo(int cmd, PVRecord& record, void* privateData,
                              paras::IoScanList*& list)
    {
        (void)cmd;
        (void)record;
        (void)privateData;
        list = 0;
        return -1;
    }

    /** @brief Input processing: refresh the record value from the device. */
    virtual long read(PVRecord& record, void* privateData)
    {
        (void)record;
        (void)privateData;
        return -1;
    }

    /**
     * @brief Output processing: push a value written by a client (for example a
     *        PVA PUT) to the device.
     */
    virtual long write(PVRecord& record, void* privateData)
    {
        (void)record;
        (void)privateData;
        return -1;
    }

    /**
     * @brief Why the last write() failed, for the client that wrote: sent as
     *        the message of the failed pvAccess PUT ("Lock not allowed in
     *        OFF").
     *
     * Empty: a generic message. Called right after a failed write(), under the
     * record's lock.
     */
    virtual std::string writeError(void* privateData) const
    {
        (void)privateData;
        return std::string();
    }

    /**
     * @brief Restore software/private bookkeeping after a rejected record
     *        update.
     *
     * The record value has already been rolled back when this is called. MUST
     * NOT issue hardware I/O.
     */
    virtual long syncPrivateState(PVRecord& record, void* privateData)
    {
        (void)record;
        (void)privateData;
        return 0;
    }

    /**
     * @brief Per-record private data, owned by the record instance and released
     *        through destroyPrivateData().
     *
     * Implementations that keep no per-record state return 0 and override
     * usesPrivateData() to return false.
     */
    virtual void* createPrivateData(PVRecord& record)
    {
        (void)record;
        return 0;
    }

    /**
     * @brief False when the implementation keeps no per-record data
     *        (createPrivateData() is then not needed).
     */
    virtual bool usesPrivateData() const { return true; }

    /**
     * @brief Free the per-record data made by createPrivateData() (the IOC
     *        calls it when the record goes away).
     */
    virtual void destroyPrivateData(void* data)
    {
        (void)data;
    }

    /**
     * @brief Whether this implementation interprets the record's INP / OUT
     *        field.
     *
     * The IOC rejects a record that sets a link its device support would
     * otherwise silently ignore.
     */
    virtual bool acceptsInputLink() const { return false; }
    /**
     * @brief Whether this implementation interprets the record's OUT field (see
     *        acceptsInputLink()).
     */
    virtual bool acceptsOutputLink() const { return false; }

    /**
     * @brief True if read()/write() set the record's timeStamp themselves (e.g.
     *        from hardware or a timing system).
     *
     * It makes TSE default to -2 for records using this device support, so the
     * IOC does not overwrite the device time with the processing time. An
     * explicit TSE field wins.
     */
    virtual bool providesTimeStamp() const { return false; }

    /**
     * @brief Alarm raised by the device for the processing just done, as EPICS
     *        device support calls recGblSetSevr(): severity 0..3, `status` an
     *        alarm condition name ("COMM", "TIMEOUT", "READ", "WRITE", "UDF",
     *        ...) and `message` the text for alarm.message (empty: the status
     *        name).
     *
     * The IOC applies it after record support (value alarms) with the EPICS
     * maximize-severity rule, so a lost device shows INVALID/COMM even when the
     * old value is inside its limits. 0: no device alarm; returning 0 with
     * `status` set to the condition raised before asks the IOC to clear that
     * alarm (it is cleared only while it is still the record's alarm), as EPICS
     * resets alarms at every processing.
     */
    virtual int deviceAlarm(void* privateData, const char*& status, std::string& message) const
    {
        (void)privateData;
        (void)status;
        (void)message;
        return 0;
    }

    /** @brief Asynchronous completion (see kDevicePending above). */
    virtual bool asynchronous(void* privateData) const
    {
        (void)privateData;
        return false;
    }
    /**
     * @brief Asynchronous device support: the function to call (from any task)
     *        when the pending operation has finished, so the IOC completes the
     *        processing.
     */
    virtual void setCompletion(void* privateData, const std::function<void()>& done)
    {
        (void)privateData;
        (void)done;
    }
};

#endif
