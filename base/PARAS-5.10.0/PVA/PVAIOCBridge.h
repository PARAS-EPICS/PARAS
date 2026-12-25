/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PVA_IOC_BRIDGE_H
#define PVA_IOC_BRIDGE_H

#include "IProcessVariable.h"

class IProcessVariable;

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
