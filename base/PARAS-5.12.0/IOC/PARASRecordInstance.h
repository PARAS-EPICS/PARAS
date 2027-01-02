/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PARASRecordInstance.h
 * @brief PARASRecordInstance (PARASRecordInstance.h): the IOC's run-time state
 *        of one record.
 */
#ifndef PARAS_RECORD_INSTANCE_H
#define PARAS_RECORD_INSTANCE_H

#include "PVRecord.h"
#include "MonitorDeadband.h"
#include "DbLink.h"

#include "OSALAtomic.h"
#include <cstdint>
#include <vector>

#include <string>

class RecordSupport;
class DeviceSupport;
namespace paras { class IoScanList; }

/**
 * @brief Runtime state of one record (the PARAS equivalent of a dbCommon plus
 *        its support pointers).
 *
 * Created during IOC initialization; owned by PARASIOC once added.
 */
class PARASRecordInstance
{
public:
    /** @brief How the record is triggered (the SCAN field). */
    enum ScanMode
    {
        ScanPassive,   // only by PUT, a forward link, or an explicit request
        ScanPeriodic,  // by the periodic scanner, every scanPeriodMs
        ScanIoIntr,    // when its device's IoScanList is requested
        ScanEvent      // when the event named by EVNT is posted
    };

    PARASRecordInstance();
    ~PARASRecordInstance();

    /** @brief Until addRecord() moves it into PVDatabase. */
    PVRecord record;
    std::string name;
    std::string type;
    std::string deviceType;        ///< DTYP, as given in the database

    RecordSupport* recordSupport;
    DeviceSupport* deviceSupport;

    /** @brief Per-record device-support state, released in the destructor. */
    void* devicePrivate;
    /**
     * @brief Condition of the device alarm last put on the record ("COMM"),
     *        empty when none: that alarm is the device's to lower or clear.
     */
    std::string deviceAlarmStatus;

    /**
     * @brief True while the record's alarm is one its links raised (MS, MSS,
     *        MSI): that alarm is the links' to lower or clear at the next
     *        processing.
     */
    bool linkAlarmRaised;
    std::string linkAlarmMessage;   ///< the message it set

    /** @brief True after the PVRecord has been transferred into PVDatabase. */
    bool addedToDatabase;

    ScanMode scanMode;
    unsigned int scanPeriodMs;     ///< ScanPeriodic only
    int scanPriority;              ///< PRIO: 0 LOW (default), 1 MEDIUM, 2 HIGH: which scan task
    std::string eventName;         ///< ScanEvent only (EVNT field)
    paras::IoScanList* ioScanList; ///< ScanIoIntr: from getIoIntInfo()

    /**
     * @brief Forward link (FLNK): the record processed after this one.
     *
     * The name is resolved to an instance once every record has been created.
     */
    std::string forwardLinkName;
    PARASRecordInstance* forwardLink;

    /**
     * @brief TSE: 0 = IOC stamps the current time after processing, -2 = device
     *        support sets timeStamp (see IOC/RecordTimeStamp.h).
     */
    int timeStampEvent;

    /**
     * @brief PINI: process once when the IOC starts (PARASIOC::processAtInit(),
     *        called by startScanner()), so the record has a value, alarm and
     *        timestamp before scanning begins.
     */
    bool processAtInit;
    bool initProcessed;   /* PINI already done */

    /**
     * @brief Monitor deadbands (MDEL, ADEL; 0 = on change, < 0 = always) and
     *        the last posted state, for the event mask of each processing.
     */
    double mdel;
    double adel;
    paras::MonitorState monitorState;

    /**
     * @brief Database links (IOC/PARASIOCLinks.cpp).
     *
     * `field` is the link field (INP, INPA, DOL, OUT, LNK1, ...), `value` the
     * field of this record the link fills (input) or supplies (output): VAL,
     * RVAL, A, DO1, OVAL, ... `target` is resolved once every record exists (0:
     * unresolved).
     */
    struct LinkBinding
    {
        std::string field;
        std::string value;
        int index;                       ///< fanout/seq/dfanout: link number
        paras::DbLink link;
        PARASRecordInstance* target;
        /** @brief An unbound link. */
        LinkBinding() : field(), value(), index(0), link(), target(0) {}
    };
    std::vector<LinkBinding> inputLinks;     ///< read before processing
    std::vector<LinkBinding> outputLinks;    ///< written after processing
    std::vector<LinkBinding> processLinks;   ///< fanout LNKn: processed after

    /**
     * @brief Asynchronous device support (EPICS PACT; DeviceSupport.h,
     *        kDevicePending). asyncCapable: the device said so at start.
     *        asyncState: Idle; Active while its I/O runs (scans are skipped and
     *        counted in asyncOverruns); Done when the device has called the
     *        completion and the completing processing is queued.
     */
    enum AsyncState { AsyncIdle = 0, AsyncActive = 1, AsyncDone = 2 };
    bool asyncCapable;
    pva::osal::Atomic<int> asyncState;
    pva::osal::Atomic<uint32_t> asyncOverruns;
};

#endif
