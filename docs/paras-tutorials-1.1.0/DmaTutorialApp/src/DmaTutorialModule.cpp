// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DmaTutorialModule.cpp
 * @brief DmaTutorial support module: device support "Kernel DMA" (DevDmaKernel)
 *        for ndarray records, fed by the parasdma DMA ring or its in-process
 *        simulation (INP "\@sim").
 *
 * An IOC uses it with:
 *   PARAS_USE_MODULE(DmaTutorial);
 *   ioc.addModule(PARAS_MODULE_REF(DmaTutorial));
 */
#include "ParasModule.h"
#include "DevDmaKernel.h"

#ifndef APP_VERSION
#define APP_VERSION "0.0.0"
#endif

static DevDmaKernel s_dmaKernel;

/**
 * @brief Module DmaTutorial: the "Kernel DMA" device support and its device()
 *        line.
 */
PARAS_MODULE(DmaTutorial, APP_VERSION)
{
    return module.deviceSupport("devDmaKernel", &s_dmaKernel);
}
