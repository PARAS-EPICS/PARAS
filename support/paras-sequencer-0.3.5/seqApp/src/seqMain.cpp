// SPDX-License-Identifier: LicenseRef-PARAS
/*
 * seqApp: the paras-sequencer IOC (README.md).
 *
 *   cd iocBoot/iocseq && ../../bin/LINUX/seqApp st.cmd
 *
 * A standard PARAS IOC (paras::iocMain) with the "pseq" module: st.cmd loads
 * each machine with seqLoad before iocInit; every machine publishes its
 * status records ($(SEQ)<machine>: STATE, CMD, CMDS, ...) over pvAccess,
 * Secure PVA and Channel Access, and reaches its PVs through the PARAS client.
 */
#include "ParasIoc.h"

PARAS_USE_MODULE(pseq);

int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) {
        return ioc.addModule(PARAS_MODULE_REF(pseq));
    });
}
