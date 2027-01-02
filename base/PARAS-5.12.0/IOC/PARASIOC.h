/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PARASIOC.h
 * @brief The IOC's record engine: what happens to a record from the .db file to
 *        every processing.
 */
#ifndef PARAS_IOC_H
#define PARAS_IOC_H

#include "PARASRecordInstance.h"
#include "IProcessVariable.h"
#include "DBRecord.h"
#include "IoScan.h"
#include "paras_config.h"

namespace pva { namespace osal { class ITask; class IMutex; class IEvent; } }
#if PARAS_SCANNER
#include "Scanner/ScannerService.h"
#include "Scanner/IoScanService.h"
#endif
#include <functional>
#include "OSALAtomic.h"
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

class PVDatabase;

/** @brief ao longout bo mbbo mbboDirect stringout (IOC/PARASIOCLinks.cpp). */
bool isOutputRecordType(const std::string& type);

/**
 * @brief The IOC: joins database values, record support, device support and
 *        scanning.
 *
 * IOC facade joining database values, record support, device support and
 * scanning. records_ owns every registered PARASRecordInstance. The PVA
 * transport calls get()/put(); scanning calls processRecord(), which
 * publishes successful results to monitor subscribers and follows forward
 * links.
 *
 * Initialization follows the EPICS iocInit order (loadRecords()):
 *   1. RSET init() for every record support, DSET init(0) for every device
 *      support declared in the DBD
 *   2. pass 0: create every record and call record support initRecord(0)
 *   3. resolve forward links (FLNK) between the records
 *   4. pass 1: record support initRecord(1), device support initRecord(),
 *      and get_ioint_info for SCAN "I/O Intr" records, for every record
 *   5. DSET init(1)
 *   6. add every record to PVDatabase and register its scanning
 */
class PARASIOC : public IProcessVariable
{
public:
    explicit PARASIOC(PVDatabase& database);
    ~PARASIOC();

    /**
     * @brief Initialize and add every record of a database in EPICS order (see
     *        above).
     *
     * On failure nothing from `defs` is left half-initialized: records not yet
     * added are destroyed. Call before startScanner(). PINI records are
     * processed at startScanner()/processAtInit(), not here.
     */
    bool loadRecords(const std::vector<DBRecordDef>& defs);

    /**
     * @brief Initialize one record on its own (both passes).
     *
     * For tests and tools; a forward link must name a record that is already
     * added, or itself. Use loadRecords() for databases.
     */
    bool initializeRecord(const DBRecordDef& def,
                          PARASRecordInstance& instance);

    /**
     * @brief Add an initialized record to PVDatabase and register its scanning.
     *
     * Only while scanning is stopped. Takes ownership on success.
     */
    bool addRecord(PARASRecordInstance& instance);

    /**
     * @brief Process a record now on the calling thread, publish the result,
     *        and follow its forward link (EPICS dbProcess + FLNK).
     */
    bool processRecord(PARASRecordInstance& instance);
    bool processRecord(const std::string& name);

    /**
     * @brief Post the event named by EVNT (EPICS post_event): every record with
     *        SCAN "Event" and that EVNT is processed on the I/O scan task.
     *
     * Returns false if no record listens to the event.
     */
    bool postEvent(const std::string& eventName);

    /* Start/stop periodic, I/O Intr and Event scanning. Built without the
     * scanner component (PARAS_SCANNER=n) these are no-ops, and records
     * with a non-Passive SCAN are rejected at initialization. */
    /**
     * @brief Starts the IOC: PINI processing (processAtInit), then scanning.
     *
     * Set the clock before this if PINI records should get a timestamp.
     */
    bool startScanner();
    /**
     * @brief Process PINI YES records once each (also called by
     *        startScanner()).
     */
    void processAtInit();
    void stopScanner();

    /**
     * @brief Called after every successful processing with a copy of the new
     *        value and its PVDatabase::nextUpdateSequence() stamp.
     *
     * Runs on the processing thread (often a scan task), so it must not block.
     */
    typedef std::function<void(const std::string& name,
                               const TypeDef& type,
                               const PVValue& value,
                               uint64_t sequence)> MonitorPublisher;
    void setMonitorPublisher(const MonitorPublisher& publisher);

    /**
     * @brief Monitor events with EPICS semantics: called when a processing
     *        raised at least one event (DBE_VALUE past MDEL, DBE_LOG past ADEL,
     *        DBE_ALARM on a STAT/SEVR change; see MonitorDeadband.h), with that
     *        mask.
     *
     * Covers scan, forward-link and put() processing. Same threading rules as
     * MonitorPublisher. Independent of setMonitorPublisher(), which is still
     * called after every scan and forward-link processing, as before.
     */
    typedef std::function<void(const std::string& name,
                               const TypeDef& type,
                               const PVValue& value,
                               uint64_t sequence,
                               uint16_t eventMask)> MonitorEventPublisher;
    void setMonitorEventPublisher(const MonitorEventPublisher& publisher);


    PARASRecordInstance* findRecord(const std::string& name);
    std::vector<std::string> listRecordNames() const;
    bool withRecord(const std::string& name,
                    const std::function<void(const PVRecord&)>& fn) const;

    virtual bool get(const std::string& name,
                     PVSnapshot& snapshot);

    /**
     * @brief Write, then process (like a PUT to VAL with process-passive), then
     *        follow the forward link.
     */
    virtual bool put(const std::string& name,
                     const PVValue& value);
    virtual bool put(const std::string& name,
                     const PVValue& value,
                     std::string& error);

    /**
     * @brief Access security: the record's ASG field and the field's level
     *        decide (IOC/AccessSecurity.h).
     *
     * A group PV gives the lowest access of its member records.
     */
    virtual int access(const std::string& name, const std::string& field,
                       const std::string& user, const std::string& host);

private:
    PARASIOC(const PARASIOC&);
    PARASIOC& operator=(const PARASIOC&);

    bool initializeSupports(int after);
    bool createInstance(const DBRecordDef& def, PARASRecordInstance& instance);
    bool initRecordPass(PARASRecordInstance& instance, int pass);
    bool resolveForwardLink(PARASRecordInstance& instance,
                            const std::vector<PARASRecordInstance*>& pending);
    bool scanningRunning() const;

    /**
     * @brief `completing`: the processing that finishes asynchronous device I/O
     *        (input links are not read again; see completeAsync).
     */
    bool processChain(PARASRecordInstance& instance,
                      std::vector<const PARASRecordInstance*>& chain, bool completing = false);
    /**
     * @brief A value read through an input link: the number or text, the
     *        source's alarm and the link's MS mode.
     */
    struct LinkValue
    {
        bool ok;            ///< read succeeded
        double number;
        std::string text;
        bool isText;
        int severity;       ///< the source's alarm severity (for MS)
        int status;         ///< the source's alarm status and message (MSS)
        std::string message;
        bool ms;
        int msMode;         ///< paras::DbLink::MsMode
        /** @brief Nothing read. */
        LinkValue() : ok(false), number(0.0), text(), isText(false), severity(0), status(0),
                      message(), ms(false), msMode(0) {}
    };
    typedef std::vector<std::pair<const PARASRecordInstance::LinkBinding*, LinkValue> > LinkInputs;
    /**
     * @brief One record's processing.
     *
     * `completing` as for processChain; `pending` (if given) is set when the
     * device started asynchronous I/O: nothing was stamped or posted, and the
     * links wait for the completion.
     */
    bool processOne(PARASRecordInstance& instance, const LinkInputs* inputs = 0, bool completing = false,
                    bool* pending = 0);

    /** @brief Database links (IOC/PARASIOCLinks.cpp). */
    bool setupLinks(const DBRecordDef& def, PARASRecordInstance& instance, const std::string& dtyp);
    bool resolveLinks(PARASRecordInstance& instance,
                      const std::vector<PARASRecordInstance*>& pending);
    LinkInputs fetchInputs(PARASRecordInstance& instance,
                           std::vector<const PARASRecordInstance*>& chain);
    void applyInputs(PARASRecordInstance& instance, PVRecord& record, const LinkInputs& inputs,
                     bool writeDol = true);
    void applyLinkAlarm(PARASRecordInstance& instance, PVRecord& record, const LinkInputs& inputs);
    bool readLinkField(PARASRecordInstance& target, const std::string& field, LinkValue& out);
    void writeOutputs(PARASRecordInstance& instance,
                      std::vector<const PARASRecordInstance*>& chain);
    bool writeLinkField(PARASRecordInstance& target, const paras::DbLink& link,
                        const LinkValue& value, std::vector<const PARASRecordInstance*>& chain);
    bool putChain(PARASRecordInstance& instance, const PVValue& value,
                  std::vector<const PARASRecordInstance*>& chain, std::string* error = 0);
    /**
     * @brief After a record posted monitor events (processOne, putChain, an NPP
     *        link write): refresh its group PVs, then process its CP
     *        dependents.
     */
    void afterPost(const PARASRecordInstance& source, uint16_t eventMask);
    void notifyCp(const PARASRecordInstance& source, uint16_t eventMask);
    void queueWork(PARASRecordInstance* process, const std::function<void()>& action,
                   unsigned delayMs);
    void workerLoop();
    bool startWorker();
    void stopWorker();

public:
    /**
     * @brief Group PVs (IOC/PARASIOCGroups.cpp): info(Q:group, {...}) as QSRV.
     */
    struct GroupMember
    {
        /**
         * @brief What a group member maps: a whole record (PLAIN), its value
         *        only (SCALAR), or only its meta data (META).
         */
        enum Kind { PLAIN, SCALAR, META };
        std::string path;                 // field path in the group
        std::string record;               // member record
        Kind kind;
        bool triggerAll;                  // +trigger "*"
        std::vector<std::string> triggers;// +trigger: group paths this member posts
        bool putOrderSet;                 // +putorder given: the member is writable
        int putOrder;
        PARASRecordInstance* instance;
    };
    /**
     * @brief One group PV: its name, structure ID, whether puts and gets are
     *        atomic, and its members.
     */
    struct GroupPV
    {
        std::string name;
        std::string id;
        bool atomic;
        std::vector<GroupMember> members;
    };
    /**
     * @brief The groups of this IOC (after loadRecords), for the shell and
     *        tests.
     */
    const std::vector<GroupPV>& groups() const { return groups_; }

private:
    bool buildGroups(const std::vector<DBRecordDef>& defs);
    void updateGroups(const PARASRecordInstance& source, uint16_t eventMask);
    bool refreshGroup(std::size_t group, const std::vector<std::size_t>& members,
                      bool publish, uint16_t eventMask);
    bool putGroup(std::size_t group, const PVValue& value);
    void followForwardLink(PARASRecordInstance& instance,
                           std::vector<const PARASRecordInstance*>& chain);

    /**
     * @brief Asynchronous device support: give each such record its completion
     *        callback (at start), and finish the record when it is called.
     */
    void enableAsync(PARASRecordInstance& instance);
    void completeAsync(PARASRecordInstance& instance);

    /**
     * @brief Completions may arrive from a device task after this IOC is gone:
     *        they hold the gate and do nothing once `alive` is false.
     */
    struct AsyncGate
    {
        pva::osal::IMutex* mutex;
        bool alive;
        /** @brief An open gate with its mutex. */
        AsyncGate() : mutex(pva::osal::createMutex()), alive(true) {}
        /** @brief Frees the mutex. */
        ~AsyncGate() { delete mutex; }
        AsyncGate(const AsyncGate&) = delete;
        AsyncGate& operator=(const AsyncGate&) = delete;
    };
    std::shared_ptr<AsyncGate> asyncGate_;

    std::vector<GroupPV> groups_;
    std::map<std::string, std::size_t> groupIndex_;
    std::map<const PARASRecordInstance*, std::vector<std::pair<std::size_t, std::size_t> > > groupMembers_;

    /** @brief CP links: records to process when a record posts (by source). */
    std::map<const PARASRecordInstance*, std::vector<PARASRecordInstance*> > cpDependents_;

    /** @brief IOC worker task: CP processing, delayed seq/calcout outputs. */
    struct WorkItem
    {
        PARASRecordInstance* process;     ///< record to process, or 0
        std::function<void()> action;     ///< or an action
        unsigned remainingMs;
    };
    pva::osal::ITask* worker_;
    pva::osal::IMutex* workMutex_;
    pva::osal::IEvent* workWake_;
    std::deque<WorkItem> work_;
    pva::osal::Atomic<bool> workerRunning_;

    PVDatabase& database_;
    MonitorPublisher monitorPublisher_;
    MonitorEventPublisher monitorEventPublisher_;

    bool supportsInitialized_;   ///< RSET init() and DSET init(0) done
    bool devicesFinalized_;      ///< DSET init(1) done

    /**
     * @brief IOC owns the record instances.
     *
     * Read-only once scanning starts.
     */
    std::map<std::string, PARASRecordInstance*> records_;
    /**
     * @brief alias() names -> the record's own name (DBRecordDef::aliases).
     */
    std::map<std::string, std::string> aliases_;
    const std::string& ownName(const std::string& name) const;
    /** @brief Records in database (load) order, for PINI processing. */
    std::vector<PARASRecordInstance*> initOrder_;

#if PARAS_SCANNER
    /**
     * @brief Declared before the services so they are destroyed after them.
     */
    std::map<std::string, std::unique_ptr<paras::IoScanList> > eventLists_;
    /**
     * @brief One periodic scanner and one I/O-scan service per PRIO (LOW,
     *        MEDIUM, HIGH), each with its own task at its own priority.
     */
    std::unique_ptr<paras::ScannerService> scanner_[paras::IoScanList::kPriorities];
    std::unique_ptr<paras::IoScanService> ioScan_[paras::IoScanList::kPriorities];
#endif
};

#endif
