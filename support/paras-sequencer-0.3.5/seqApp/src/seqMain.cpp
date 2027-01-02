// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file seqMain.cpp
 * @brief seqApp: the paras-sequencer IOC (README.md).
 *
 *   cd iocBoot/iocseq && ../../bin/LINUX/seqApp st.cmd
 *
 * A standard PARAS IOC (paras::iocMain) with the "pseq" module: st.cmd loads
 * each machine with seqLoad before iocInit; every machine publishes its
 * status records ($(SEQ)\<machine>: STATE, CMD, CMDS, ...) over pvAccess,
 * Secure PVA and Channel Access, and reaches its PVs through the PARAS client.
 */
#include "ParasIoc.h"

/**
 * @brief The module "pseq" (seqModule.cpp) registers the sequencer's device
 *        supports and its shell commands (seqLoad, seqShow, ...).
 *
 * The program is otherwise a plain PARAS IOC: iocMain reads st.cmd and runs the
 * shell.
 */
PARAS_USE_MODULE(pseq);

/**
 * @brief pseq: the generic IOC with the sequencer module (st.cmd or .db files).
 */
int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) {
        return ioc.addModule(PARAS_MODULE_REF(pseq));
    });
}
