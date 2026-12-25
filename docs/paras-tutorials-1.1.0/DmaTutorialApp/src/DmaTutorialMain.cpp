// SPDX-License-Identifier: LicenseRef-PARAS
/*
 * DmaTutorial: a PARAS IOC with the DmaTutorial support module (DTYP
 * "Kernel DMA" for ndarray records).
 *
 *   cd iocBoot/iocDmaTutorial && ../../bin/LINUX/DmaTutorial st.cmd
 */
#include "ParasIoc.h"
#include "ParasModule.h"

PARAS_USE_MODULE(DmaTutorial);

int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) {
        return ioc.addModule(PARAS_MODULE_REF(DmaTutorial));
    });
}
