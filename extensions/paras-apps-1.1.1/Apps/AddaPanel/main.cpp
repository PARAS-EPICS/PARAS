// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief AddaPanel: operator panel of the adda control loop (addapanel.h).
 * AddaPanel [prefix]   e.g. AddaPanel adda:
 */
#include "addapanel.h"
#include "ParasPVManager.h"
#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    const QString prefix = QString("pva://") + (argc > 1 ? argv[1] : "adda:");
    ParasPVManager pvs;
    AddaPanel panel(&pvs, prefix);
    panel.setWindowTitle("Loop " + prefix.mid(6));
    panel.resize(1100, 560);
    panel.show();
    return app.exec();
}
