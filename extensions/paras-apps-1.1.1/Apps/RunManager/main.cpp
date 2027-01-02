// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief RunManager: the console of the PARAS RunManager (paras-sequencer
 *        seqApp).
 *
 *   RunManager [--config runmanager.ini]
 *
 * Without --config it reads runmanager.ini from the working directory, then
 * from the directory of the executable. The PVs are reached with the usual
 * EPICS_PVA_* variables; with EPICS_PVA_TLS_KEYCHAIN set, over Secure PVA,
 * and every command carries the operator's x509 identity.
 */
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>

#include "runconfig.h"
#include "runwindow.h"

/** @brief RunManager: load the configuration and show the run window. */
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("RunManager");
    QApplication::setApplicationVersion("1.0.0");

    QCommandLineParser parser;
    parser.setApplicationDescription("PARAS RunManager console (paras-sequencer)");
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption configOption(QStringList() << "c" << "config", "Settings file (INI).", "file");
    parser.addOption(configOption);
    parser.process(app);

    QString ini = parser.value(configOption);
    if (ini.isEmpty()) {
        const QString here = QDir::current().filePath("runmanager.ini");
        const QString beside = QDir(QCoreApplication::applicationDirPath()).filePath("runmanager.ini");
        ini = QFileInfo(here).isReadable() ? here : beside;
    }
    QString error;
    const RunConfig cfg = RunConfig::load(ini, &error);
    if (!error.isEmpty()) {
        QMessageBox::critical(nullptr, "RunManager", "Settings: " + error +
                              "\n\nStart with --config <path to runmanager.ini>.");
        return 1;
    }
    /* The PARAS client sends names without "pva://" or "ca://" over Channel
     * Access unless PARAS_CLIENT_PROVIDER says otherwise; the seqApp and its
     * run PVs are pvAccess (and Secure PVA). Set before the PV manager makes
     * its client context. */
    if (!qEnvironmentVariableIsSet("PARAS_CLIENT_PROVIDER"))
        qputenv("PARAS_CLIENT_PROVIDER", cfg.provider.toLatin1());
    RunWindow *w = new RunWindow(cfg);
    w->setAttribute(Qt::WA_DeleteOnClose);
    /* Fit the screen (a laptop or a VM window is often under 1000 px high). */
    w->showMaximized();
    return app.exec();
}
