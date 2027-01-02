// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file gatewayMain.cpp
 * @brief gateway: the PARAS gateway IOC (README.md).
 *
 *   cd iocBoot/iocGateway && ../../bin/LINUX/gateway st.cmd
 *
 * A standard PARAS IOC (paras::iocMain) with the "Gateway" device support
 * module added: its records mirror board PVs through the PARAS client.
 */
#include "ParasIoc.h"

/**
 * @brief The gateway program is a plain PARAS IOC with the "gateway" module
 *        added; everything else (which PVs to mirror) is in the database st.cmd
 *        loads.
 */
PARAS_USE_MODULE(gateway);

int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) {
        return ioc.addModule(PARAS_MODULE_REF(gateway));
    });
}
