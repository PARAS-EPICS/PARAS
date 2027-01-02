// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief MultiKeyDemo: two-key steering of two supplies with
 *        ParasMultiKeyWidget.
 *
 * Z/X move X, . and / move Y, while the window has focus; typing in a text
 * field never moves anything. Set the PV names to the real supplies and check
 * their units before using it on powered hardware.
 */
#include <QApplication>
#include <QMainWindow>
#include <QVBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include "../../ParasQt/Widgets/ParasMultiKeyWidget.h"
#include "../../ParasQt/Core/ParasPVManager.h"

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("MultiKeyDemo");
    // PARAS icon and badge come from libParasQtCore (ParasBranding.h).

    QMainWindow window;
    QWidget *central = new QWidget(&window);
    central->setFocusPolicy(Qt::ClickFocus);
    QVBoxLayout *layout = new QVBoxLayout(central);
    layout->addWidget(new QLabel(
        "Z / X: decrease / increase X; . / /: decrease / increase Y. "
        "Typing fields are protected.", central));
    QLineEdit *operatorNote = new QLineEdit(central);
    operatorNote->setPlaceholderText("Typing here must not move the magnet");
    layout->addWidget(operatorNote);
    window.setCentralWidget(central);

    ParasPVManager manager;
    ParasMultiKeyWidget::Config cfg;

    // Delta PSC232: use the IOC's actual USER_X / USER_Y prefixes.
    // SetI_con is the target/command PV. Verify its engineering-unit scaling
    // against the live IOC before enabling a powered supply.
    cfg.xCommandPV = "USER_X:SetI_con";
    cfg.yCommandPV = "USER_Y:SetI_con";
    cfg.xReadbackPV = "USER_X:SetI_con";
    cfg.yReadbackPV = "USER_Y:SetI_con";
    cfg.stepX = 0.1; cfg.stepY = 0.1;
    cfg.minX = 0.0; cfg.maxX = 10.0;
    cfg.minY = 0.0; cfg.maxY = 10.0;
    cfg.xUnit = "A"; cfg.yUnit = "A";

    ParasMultiKeyWidget *pad =
        new ParasMultiKeyWidget(&manager, cfg, &window, central);
    pad->setFocusPolicy(Qt::ClickFocus);
    layout->addWidget(pad);

    window.resize(760, 220);
    window.setWindowTitle("ParasQt MultiKey Demo");
    window.show();
    return app.exec();
}
