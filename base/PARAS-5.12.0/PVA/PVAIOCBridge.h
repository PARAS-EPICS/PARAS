/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PVAIOCBridge.h
 * @brief PVAIOCBridge: an IProcessVariable that forwards get and put to another
 *        one (the IOC), the seam between the PVA server and the record
 *        database.
 */
#ifndef PVA_IOC_BRIDGE_H
#define PVA_IOC_BRIDGE_H

#include "IProcessVariable.h"

class IProcessVariable;

/**
 * @brief An IProcessVariable that forwards every call to another one.
 *
 * The PVA server talks to this bridge, so the object behind it (the IOC's
 * PARASIOC, or a test double) can be chosen when the server is made.
 */
class PVAIOCBridge : public IProcessVariable
{
public:
    explicit PVAIOCBridge(IProcessVariable& service);

    virtual ~PVAIOCBridge();

    virtual bool get(const std::string& name,
                     PVSnapshot& snapshot);

    virtual bool put(const std::string& name,
                     const PVValue& value);

    virtual bool put(const std::string& name,
                     const PVValue& value,
                     std::string& error);

private:
    IProcessVariable& service_;
};

#endif
