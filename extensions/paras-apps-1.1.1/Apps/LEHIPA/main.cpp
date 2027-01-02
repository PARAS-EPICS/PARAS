// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief LEHIPA operator console on ParasQt (PARAS native client).
 *
 *   LEHIPA [config-dir] [--monitor]
 *
 * config-dir holds Settings.ini, "Ai Channel Settings.csv",
 * "Ao Channel Settings.csv", "Dout Button Settings.csv" and Database/
 * (TableDataBase.ini, VacuumSettings.ini). Default: ./config, then the
 * config folder beside the executable. Several consoles may run at once;
 * each gets the lowest free instance number (shown in the title).
 */
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QLockFile>
#include <QMessageBox>
#include <QScopedPointer>
#include "lehipawindow.h"

/**
 * @brief Lock the first free instance number (1-99).
 *
 * @return the lock, or null when all are taken
 */
static QLockFile *claimInstance(int *number)
{
    for (int n = 1; n < 100; ++n) {
        QLockFile *lock = new QLockFile(QDir::temp().filePath(QString("lehipa-console-%1.lock").arg(n)));
        lock->setStaleLockTime(0);
        if (lock->tryLock(0)) { *number = n; return lock; }
        delete lock;
    }
    *number = 0;
    return nullptr;
}

/**
 * @brief The linac operator console: parse the options, claim an instance
 *        number and show the window.
 */
int main(int argc, char *argv[])
{
    qputenv("KEY_VALUE_SEPERATOR", "=");
    QApplication app(argc, argv);
    QApplication::setApplicationName("LEHIPA");
    QApplication::setApplicationVersion("1.0.0");
    QApplication::setDesktopFileName("lehipa");
    QIcon icon;
    for (int size : {16, 32, 48, 64, 128, 256})
        icon.addFile(QString(":/IMAGES/paras-icon-%1.png").arg(size), QSize(size, size));
    QApplication::setWindowIcon(icon);

    QCommandLineParser parser;
    parser.setApplicationDescription("LEHIPA operator console (PARAS / ParasQt)");
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption monitor(QStringList() << "m" << "monitor", "Start in monitor mode (read only).");
    parser.addOption(monitor);
    parser.addPositionalArgument("config-dir", "Folder with Settings.ini and the channel files.");
    parser.process(app);

    QString dir = parser.positionalArguments().value(0);
    if (dir.isEmpty()) {
        const QString here = QDir::current().filePath("config");
        const QString beside = QDir(QCoreApplication::applicationDirPath()).filePath("config");
        dir = QFileInfo(here + "/Settings.ini").isReadable() ? here : beside;
    }
    dir = QDir(dir).absolutePath();
    if (!QFileInfo(dir + "/Settings.ini").isReadable()) {
        QMessageBox::critical(nullptr, "LEHIPA", QString("No Settings.ini in %1\n\nStart with: LEHIPA <config folder>").arg(dir));
        return 1;
    }
    qputenv("INI_FILE_PATH", dir.toLocal8Bit());

    int instance = 0;
    QScopedPointer<QLockFile> lock(claimInstance(&instance));

    LehipaWindow w(dir, instance, parser.isSet(monitor));
    w.showMaximized();
    return app.exec();
}
