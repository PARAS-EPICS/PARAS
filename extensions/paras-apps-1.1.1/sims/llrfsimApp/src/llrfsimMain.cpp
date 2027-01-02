// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file llrfsimMain.cpp
 * @brief llrfsim: soft IOC with simulated LLRF cavities for the LlrfControl GUI.
 *   cd iocBoot/iocllrfsim && ../../bin/LINUX/llrfsim st.cmd
 */
#include "ParasIoc.h"

namespace llrfsim { bool registerDriver(paras::Ioc& ioc); }

int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) { return llrfsim::registerDriver(ioc); });
}
