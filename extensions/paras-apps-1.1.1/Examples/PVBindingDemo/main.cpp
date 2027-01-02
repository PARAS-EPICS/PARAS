// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief PVBindingDemo: the smallest ParasQt program: a ParasPVLabel showing
 *        TEST:AI and a ParasPVLineEdit writing TEST:AO, on one ParasPVManager.
 *
 * The pva:// prefix asks for pvAccess whatever the default provider is (ca://
 * for Channel Access).
 */
#include <QApplication>
#include <QWidget>
#include <QVBoxLayout>
#include <QLabel>
#include "ParasPVManager.h"
#include "ParasPVLabel.h"
#include "ParasPVLineEdit.h"
int main(int argc,char *argv[]) {
    QApplication app(argc,argv);
    QWidget window;window.setWindowTitle("ParasQt 1.0.0 - PVA Widget Demo");
    window.resize(420,240);QVBoxLayout *layout=new QVBoxLayout(&window);
    ParasPVManager manager;
    layout->addWidget(new QLabel("TEST:AI - Read-only"));
    ParasPVLabel *display=new ParasPVLabel(&manager);
    display->setPVName("pva://TEST:AI");layout->addWidget(display);
    layout->addWidget(new QLabel("TEST:AO - Numeric write"));
    ParasPVLineEdit *editor=new ParasPVLineEdit(&manager);
    editor->setPVName("pva://TEST:AO");
    editor->setPlaceholderText("Enter value and press Enter");
    layout->addWidget(editor);window.show();return app.exec();
}
