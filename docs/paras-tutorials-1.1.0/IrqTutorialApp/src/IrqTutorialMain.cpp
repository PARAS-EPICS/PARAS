// SPDX-License-Identifier: LicenseRef-PARAS
/*
 * IrqTutorial: a PARAS IOC with the IrqTutorial support module (record type
 * irqin, DTYP "Kernel IRQ").
 *
 *   cd iocBoot/iocIrqTutorial && ../../bin/LINUX/IrqTutorial st.cmd
 */
#include "ParasIoc.h"
#include "ParasModule.h"

PARAS_USE_MODULE(IrqTutorial);

int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) {
        return ioc.addModule(PARAS_MODULE_REF(IrqTutorial));
    });
}
