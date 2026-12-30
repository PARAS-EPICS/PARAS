// SPDX-License-Identifier: LicenseRef-PARAS
/*
 * bpm: a PARAS IOC with the bpm support module.
 *
 *   cd iocBoot/iocbpm && ../../bin/LINUX/bpm st.cmd
 */
#include "ParasIoc.h"
#include "ParasModule.h"

PARAS_USE_MODULE(bpm);

int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) {
        return ioc.addModule(PARAS_MODULE_REF(bpm));
    });
}
