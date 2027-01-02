// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief LlrfPanel [PREFIX]    e.g. LlrfPanel LLRF:CAV1:
 * Finds the IOC with the EPICS_PVA_* environment (EPICS_PVA_ADDR_LIST ...).
 */
#include "llrfpanel.h"
#include "ParasPVManager.h"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    const QString prefix = QString("pva://") + (argc > 1 ? argv[1] : "LLRF:CAV1:");
    ParasPVManager pvs;
    LlrfPanel panel(&pvs, prefix);
    panel.setWindowTitle("LLRF " + prefix.mid(6));
    panel.resize(760, 560);
    panel.show();
    return app.exec();
}
