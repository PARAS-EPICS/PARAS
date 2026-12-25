// SPDX-License-Identifier: LicenseRef-PARAS
/*
 * psu: a PARAS IOC with the psu support module.
 *
 *   cd iocBoot/iocpsu && ../../bin/LINUX/psu st.cmd
 */
#include "ParasIoc.h"
#include "ParasModule.h"

PARAS_USE_MODULE(psu);

int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) {
        return ioc.addModule(PARAS_MODULE_REF(psu));
    });
}
