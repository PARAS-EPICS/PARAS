// SPDX-License-Identifier: LicenseRef-PARAS
/*
 * llrf: the LLRF acquisition IOC.
 *
 *   PC (sim):  cd iocBoot/iocllrf && ../../bin/LINUX/llrf st.cmd
 *   board:     the image runs /paras/st.cmd
 */
#include "ParasIoc.h"

#include "LlrfAcq.h"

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
