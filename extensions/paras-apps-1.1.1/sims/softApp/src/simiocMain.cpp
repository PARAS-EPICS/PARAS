// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file simiocMain.cpp
 * @brief simioc: soft IOC (records only, no driver) for the paras-apps simulators
 * that need no device simulation: TIFRLinac, LEHIPA, RFControlOperator,
 * SteererPanel, MultiKeyDemo and the RunManager demo machine.
 *   cd iocBoot/ioc\<name> && ../../bin/LINUX/simioc st.cmd
 */
#include "ParasIoc.h"

int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc&) { return true; });
}
