// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief ScopePanel [PREFIX]    e.g. ScopePanel testAPD:scope1:
 * The GUI of the scope IOC (asyn's testAsynPortDriver ported to PARAS).
 * Finds the IOC with the EPICS_PVA_* environment (EPICS_PVA_ADDR_LIST ...).
 */
#include "scopepanel.h"
#include "ParasPVManager.h"
#include <QApplication>

/** @brief ScopePanel: show the scope panel for the PV prefix. */
int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    const QString prefix = QString("pva://") + (argc > 1 ? argv[1] : "testAPD:scope1:");
    ParasPVManager pvs;
    ScopePanel panel(&pvs, prefix);
    panel.setWindowTitle("Scope " + prefix.mid(6));
    panel.resize(980, 520);
    panel.show();
    return app.exec();
}
