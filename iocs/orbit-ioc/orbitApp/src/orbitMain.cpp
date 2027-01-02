// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file orbitMain.cpp
 * @brief orbit: a PARAS IOC (paras::iocMain: st.cmd or db files on the command
 *        line).
 *
 *   cd iocBoot/iocorbit && ../../bin/LINUX/orbit st.cmd
 *
 * Device support of this App: define it as a support module (ParasModule.h)
 * and add it in the setup function below.
 */
#include "ParasIoc.h"
#include "ParasModule.h"

PARAS_USE_MODULE(bpm);   ///< record type bpm + its device supports, from $(BPM)


/**
 * @brief How a PARAS IOC program starts (as an EPICS IOC's main() with iocsh):
 *   1. paras::iocMain() creates the IOC and calls the setup function
 *      (the lambda) with it. This is where modules are added: their record
 *      types, device supports, drivers and st.cmd commands become known.
 *   2. It then runs the start-up script given on the command line (st.cmd):
 *      environment, board file, dbLoadRecords, iocInit.
 *   3. On Linux it then offers the interactive shell (paras>) until exit.
 * Returning false from the setup function stops the program with an error.
 */
int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) {
        return ioc.addModule(PARAS_MODULE_REF(bpm));
    });
}
