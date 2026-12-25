// SPDX-License-Identifier: LicenseRef-PARAS
/*
 * testioc: a PARAS IOC (paras::iocMain: st.cmd or db files on the command line).
 *
 *   cd iocBoot/ioctestioc && ../../bin/LINUX/testioc st.cmd
 *
 * Device support of this App: define it as a support module (ParasModule.h)
 * and add it in the setup function below.
 */
#include "ParasIoc.h"

// PARAS_USE_MODULE(myDevice);

int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) {
        (void)ioc;
        // return ioc.addModule(PARAS_MODULE_REF(myDevice));
        return true;
    });
}
