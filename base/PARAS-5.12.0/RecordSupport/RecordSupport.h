/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file RecordSupport.h
 * @brief RecordSupport: the base class for a record type's behaviour (the EPICS
 *        rset): initialisation, processing and puts.
 */
#ifndef PARAS_RECORD_SUPPORT_H
#define PARAS_RECORD_SUPPORT_H

class PVRecord;
class DeviceSupport;

/**
 * @brief How a record is put together (the same split as EPICS):
 *
 *   record (PVRecord)    its name, .db fields and pvAccess value tree
 *     record support     the behaviour of its record TYPE: what processing
 *                        means for an ai, a calc, a waveform ... (this class)
 *       device support   where the value comes from or goes to, chosen per
 *                        record by DTYP (DeviceSupport.h)
 *         hardware       registers, a driver, a socket, another IOC ...
 *
 * One RecordSupport object serves every record of its type, so it keeps no
 * per-record state in members. The IOC calls it with the record locked and
 * does the common work itself afterwards: time stamp, alarms from the
 * device, monitors to clients, output and forward links.
 */
class RecordSupport
{
public:

    /**
     * @brief Record supports live as long as the process; deleted through this
     *        class.
     */
    virtual ~RecordSupport() {}

    /**
     * @brief Equivalent to RSET init(): called once per record type during IOC
     *        initialization, before any record of that type is initialized.
     */
    virtual long init()
    {
        return 0;
    }

    /**
     * @brief Equivalent in concept to RSET init_record().
     *
     * pass = 0 : record-local initialization
     * pass = 1 : initialization which may depend on
     *            other records
     */
    virtual long initRecord(PVRecord& record, int pass) = 0;

    /** @brief Record processing. */
    virtual long process(PVRecord& record,
                         DeviceSupport* deviceSupport,
                         void* devicePrivate) = 0;

    /**
     * @brief Record write operation.
     *
     * Used when an external client writes a new
     * value into the record.
     */
    virtual long write(PVRecord& record,
                       DeviceSupport* deviceSupport,
                       void* devicePrivate)
    {
        (void)record;
        (void)deviceSupport;
        (void)devicePrivate;
        return -1;
    }
};

#endif
