/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_RECORD_SUPPORT_H
#define PARAS_RECORD_SUPPORT_H

class PVRecord;
class DeviceSupport;

class RecordSupport
{
public:

    virtual ~RecordSupport() {}

    /*
     * Equivalent to RSET init(): called once per record type during IOC
     * initialization, before any record of that type is initialized.
     */
    virtual long init()
    {
        return 0;
    }

    /*
     * Equivalent in concept to RSET init_record().
     *
     * pass = 0 : record-local initialization
     * pass = 1 : initialization which may depend on
     *            other records
     */
    virtual long initRecord(PVRecord& record, int pass) = 0;

    /*
     * Record processing.
     */
    virtual long process(PVRecord& record,
                         DeviceSupport* deviceSupport,
                         void* devicePrivate) = 0;

    /*
     * Record write operation.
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
