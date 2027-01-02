// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file bpmMain.cpp
 * @brief bpm: a PARAS IOC with the bpm support module.
 *
 *   cd iocBoot/iocbpm && ../../bin/LINUX/bpm st.cmd
 */
#include "ParasIoc.h"
#include "ParasModule.h"

/**
 * @brief PARAS_USE_MODULE declares the module so it can be named below;
 *        PARAS_MODULE_REF(bpm) is a reference to it. paras::iocMain() runs a
 *        PARAS IOC: it calls the lambda to add modules, then runs st.cmd
 *        (argv[1]) and, on Linux, the interactive shell.
 *
 * Its return value is the exit status.
 */
PARAS_USE_MODULE(bpm);

int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) {
        return ioc.addModule(PARAS_MODULE_REF(bpm));
    });
}
