/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DevAiTest.h
 * @brief DevAiTest: Soft Channel ai support that also logs (at DEBUG) which
 *        records selected it.
 */
#ifndef DEV_AI_TEST_H
#define DEV_AI_TEST_H

#include "DevAiSoft.h"

/**
 * @brief V17 test/probe implementation used to verify that two ai DTYP labels
 *        can select different compiled implementations.
 *
 * It deliberately reuses the soft-channel semantics while emitting a distinct
 * selection diagnostic.
 */
class DevAiTest : public DevAiSoft
{
public:
    virtual long initRecord(PVRecord& record, void* privateData);
};

#endif
