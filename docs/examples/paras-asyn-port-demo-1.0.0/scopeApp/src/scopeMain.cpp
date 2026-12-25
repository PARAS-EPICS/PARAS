// SPDX-License-Identifier: LicenseRef-PARAS
/*
 * scope: the IOC of asyn's testAsynPortDriver, ported to PARAS.
 *   cd iocBoot/iocscope && ../../bin/LINUX/scope st.cmd
 */
#include "ParasIoc.h"
#include "testAsynPortDriver.h"

int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) { return scope::registerDriver(ioc); });
}
