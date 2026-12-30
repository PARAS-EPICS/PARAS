/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef DEV_AI_TEST_H
#define DEV_AI_TEST_H

#include "DevAiSoft.h"

/* V17 test/probe implementation used to verify that two ai DTYP labels can
 * select different compiled implementations. It deliberately reuses the
 * soft-channel semantics while emitting a distinct selection diagnostic. */
class DevAiTest : public DevAiSoft
{
public:
    virtual long initRecord(PVRecord& record, void* privateData);
};

#endif
