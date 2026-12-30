// SPDX-License-Identifier: LicenseRef-PARAS
/*
 * orbit: a PARAS IOC (paras::iocMain: st.cmd or db files on the command line).
 *
 *   cd iocBoot/iocorbit && ../../bin/LINUX/orbit st.cmd
 *
 * Device support of this App: define it as a support module (ParasModule.h)
 * and add it in the setup function below.
 */
#include "ParasIoc.h"
#include "ParasModule.h"

PARAS_USE_MODULE(bpm);   // record type bpm + its device supports, from $(BPM)


int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) {
        return ioc.addModule(PARAS_MODULE_REF(bpm));
    });
}
