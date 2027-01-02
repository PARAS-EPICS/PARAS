// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief TIFRLinac: LINAC master control on the PARAS native client (ParasQt).
 *
 *   TIFRLinac [--config tifrlinac.ini]
 *
 * Without --config it reads tifrlinac.ini from the working directory, then
 * from the directory of the executable.
 */
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QMessageBox>

#include "tifrconfig.h"
#include "tifrwindow.h"

/**
 * @brief The linac resonator console: load the configuration and show the
 *        window.
 */
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("TIFRLinac");
    QApplication::setApplicationVersion("1.0.0");
    QApplication::setDesktopFileName("tifrlinac"); // matches tifrlinac.desktop (Wayland/taskbar icon)

    // PARAS icon for every window, the taskbar and Alt-Tab.
    QIcon icon;
    for (int size : {16, 32, 48, 64, 128, 256})
        icon.addFile(QStringLiteral(":/IMAGES/paras-icon-%1.png").arg(size), QSize(size, size));
    QApplication::setWindowIcon(icon);

    QCommandLineParser parser;
    parser.setApplicationDescription("LINAC master control (PARAS / ParasQt)");
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption configOption(QStringList() << "c" << "config", "Settings file (INI).", "file");
    parser.addOption(configOption);
    parser.process(app);

    QString ini = parser.value(configOption);
    if (ini.isEmpty()) {
        const QString here = QDir::current().filePath("tifrlinac.ini");
        const QString beside = QDir(QCoreApplication::applicationDirPath()).filePath("tifrlinac.ini");
        ini = QFileInfo(here).isReadable() ? here : beside;
    }

    QString error;
    const TifrConfig cfg = TifrConfig::load(ini, &error);
    if (!error.isEmpty()) {
        QMessageBox::critical(nullptr, "TIFRLinac", "Settings: " + error +
                              "\n\nStart with --config <path to tifrlinac.ini>.");
        return 1;
    }

    TifrWindow *w = new TifrWindow(cfg);
    w->setAttribute(Qt::WA_DeleteOnClose);
    w->showMaximized();
    return app.exec();
}
