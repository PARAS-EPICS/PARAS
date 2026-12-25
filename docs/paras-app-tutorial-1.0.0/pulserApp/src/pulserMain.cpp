// SPDX-License-Identifier: LicenseRef-PARAS
/*
 * pulser: the IOC of the ported asyn driver.
 *   cd iocBoot/iocpulser && ../../bin/LINUX/pulser st.cmd
 */
#include "ParasIoc.h"
#include "pulserDriver.h"

int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) { return pulser::registerDriver(ioc); });
}
