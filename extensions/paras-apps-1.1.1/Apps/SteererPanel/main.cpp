// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief SteererPanel: two Delta PSC232 steerer supplies with two-key keyboard
 *        steering, on the PARAS native client (ParasQt).
 *
 *   SteererPanel [--config steerer.ini]
 *
 * Without --config it reads steerer.ini from the working directory, then
 * from the directory of the executable.
 */
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>

#include "SteererWindow.h"

/** @brief SteererPanel: load the configuration and show the window. */
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("SteererPanel");
    QApplication::setApplicationVersion("1.0.0");

    QCommandLineParser parser;
    parser.setApplicationDescription("PSC232 steerer panel (PARAS / ParasQt)");
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption configOption(QStringList() << "c" << "config",
                                    "Settings file (INI).", "file");
    parser.addOption(configOption);
    parser.process(app);

    QString ini = parser.value(configOption);
    if (ini.isEmpty()) {
        const QString here = QDir::current().filePath("steerer.ini");
        const QString beside = QDir(QCoreApplication::applicationDirPath()).filePath("steerer.ini");
        ini = QFileInfo(here).isReadable() ? here : (QFileInfo(beside).isReadable() ? beside : QString());
    }

    QString error;
    const SteererConfig cfg = SteererConfig::load(ini, &error);
    if (!error.isEmpty()) {
        QMessageBox::critical(nullptr, "SteererPanel", "Settings: " + error);
        return 1;
    }

    SteererWindow w(cfg);
    w.resize(820, 420);
    w.show();
    return app.exec();
}
