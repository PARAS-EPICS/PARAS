// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file llrfMain.cpp
 * @brief llrf: the LLRF acquisition IOC.
 *
 *   PC (sim):  cd iocBoot/iocllrf && ../../bin/LINUX/llrf st.cmd
 *   board:     the image runs /paras/st.cmd
 */
#include "ParasIoc.h"

#include "LlrfAcq.h"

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
        (void)ioc;
        // Before the board file loads (halLoadBoard in st.cmd): the board's
        // "driver = llrf-acq llrf0" line needs the type registered.
        llrf::registerLlrfAcq();
        return true;
    });
}
