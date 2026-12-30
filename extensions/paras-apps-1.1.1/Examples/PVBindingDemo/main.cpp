// SPDX-License-Identifier: LicenseRef-PARAS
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
