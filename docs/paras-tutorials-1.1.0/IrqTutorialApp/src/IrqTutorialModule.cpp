// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file IrqTutorialModule.cpp
 * @brief IrqTutorial support module: the record type "irqin"
 *        (IrqInRecordSupport) and its device support "Kernel IRQ"
 *        (DevIrqKernel).
 *
 * The DTYP line is in IrqTutorialSupport.dbd, which st.cmd loads after the
 * module is added.
 *
 * An IOC uses it with:
 *   PARAS_USE_MODULE(IrqTutorial);
 *   ioc.addModule(PARAS_MODULE_REF(IrqTutorial));
 */
#include "ParasModule.h"
#include "DevIrqKernel.h"
#include "IrqInRecordSupport.h"

#ifndef APP_VERSION
#define APP_VERSION "0.0.0"
#endif

static IrqInRecordSupport s_irqinSupport;
static DevIrqKernel s_irqKernel;

/**
 * @brief Module IrqTutorial: the irqin record type, the "Kernel IRQ" device
 *        support and their DBD lines.
 */
PARAS_MODULE(IrqTutorial, APP_VERSION)
{
    /* A new record type needs both its PV structure (create function) and
     * its behaviour (record support); then the device support for it. */
    return module.recordType("irqin", &IrqInRecordSupport::createRecord, &s_irqinSupport) &&
           module.deviceSupport("devIrqKernel", &s_irqKernel);
}
