/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef IPROCESS_VARIABLE_H
#define IPROCESS_VARIABLE_H

#include <string>
#include "PVValue.h"
#include "TypeDef.h"

struct PVSnapshot
{
    std::string name;
    const TypeDef* type;
    PVValue value;

    /*
     * These will be populated by the record layer
     * as the monitoring architecture develops.
     */
    int severity;
    bool udf;

    PVSnapshot()
        : name(),
          type(),
          value(),
          severity(0),
          udf(false)
    {
    }
};

class IProcessVariable
{
public:
    virtual ~IProcessVariable() {}

    virtual bool get(const std::string& name,
                     PVSnapshot& snapshot) = 0;

    virtual bool put(const std::string& name,
                     const PVValue& value) = 0;
    /* The same; on failure `error` may say why (the device's
     * DeviceSupport::writeError()), for the client's PUT status. */
    virtual bool put(const std::string& name,
                     const PVValue& value,
                     std::string& error)
    {
        (void)error;
        return put(name, value);
    }

    /*
     * Subscribe/unsubscribe will be added when
     * MonitorManager is implemented.
     */
};

#endif
