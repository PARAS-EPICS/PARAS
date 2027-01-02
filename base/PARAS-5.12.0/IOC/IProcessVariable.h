/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file IProcessVariable.h
 * @brief IProcessVariable: the interface between the protocol servers (PVA, CA)
 *        and the IOC's records: snapshots, puts, monitors and access rights.
 */
#ifndef IPROCESS_VARIABLE_H
#define IPROCESS_VARIABLE_H

#include <string>
#include "PVValue.h"
#include "TypeDef.h"

/**
 * @brief A copy of a PV as a protocol server reads it: name, layout, value,
 *        severity and UDF.
 */
struct PVSnapshot
{
    std::string name;
    const TypeDef* type;
    PVValue value;

    /**
     * @brief These will be populated by the record layer as the monitoring
     *        architecture develops.
     */
    int severity;
    bool udf;

    /** @brief An empty snapshot. */
    PVSnapshot()
        : name(),
          type(),
          value(),
          severity(0),
          udf(false)
    {
    }
};

/**
 * @brief The interface the protocol servers (pvAccess, Channel Access) use to
 *        reach the IOC's records by name: get a snapshot of a PV's value, or
 *        put a new value (which processes the record as EPICS dbPutField does).
 */
class IProcessVariable
{
public:
    /** @brief Implementations are deleted through this interface. */
    virtual ~IProcessVariable() {}

    /**
     * @brief A snapshot of PV `name` (value, layout, severity).
     *
     * @return false when there is no such PV
     */
    virtual bool get(const std::string& name,
                     PVSnapshot& snapshot) = 0;

    /**
     * @brief Write `value` (the fields present) to PV `name`, processing the
     *        record as dbPutField does.
     *
     * @return false when the PV does not exist or refused the value
     */
    virtual bool put(const std::string& name,
                     const PVValue& value) = 0;
    /**
     * @brief The same; on failure `error` may say why (the device's
     *        DeviceSupport::writeError()), for the client's PUT status.
     */
    virtual bool put(const std::string& name,
                     const PVValue& value,
                     std::string& error)
    {
        (void)error;
        return put(name, value);
    }

    /**
     * @brief Access security (IOC/AccessSecurity.h): what a client (user, host)
     *        may do with the field `field` ("VAL" for the value) of PV `name`:
     *        0 none, 1 read, 2 write, 3 rpc (paras::as::Access).
     *
     * Without access security everything is allowed.
     */
    virtual int access(const std::string& name, const std::string& field,
                       const std::string& user, const std::string& host)
    {
        (void)name; (void)field; (void)user; (void)host;
        return 3;
    }

    /*
     * Subscribe/unsubscribe will be added when
     * MonitorManager is implemented.
     */
};

#endif
