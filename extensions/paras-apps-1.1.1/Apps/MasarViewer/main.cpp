// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief MasarViewer: the MASAR Viewer on the PARAS archive service (ParasQt).
 *
 *   MasarViewer [--service PARAS:ARCHIVE] [--timeout 10]
 *
 * The service is paras-archive-service (Archiver/Retrieval); it is found with
 * the usual EPICS_PVA_* environment (EPICS_PVA_ADDR_LIST, ...).
 */
#include <QApplication>
#include <QCommandLineParser>

#include "MasarWindow.h"

/** @brief MasarViewer: show the window for the archive service. */
int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("MasarViewer"));
    QApplication::setApplicationVersion(QStringLiteral("1.0.0"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("MASAR Viewer on the PARAS archive service"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption serviceOption(QStringList() << QStringLiteral("s") << QStringLiteral("service"),
                                     QStringLiteral("Archive service channel."), QStringLiteral("name"),
                                     QStringLiteral("PARAS:ARCHIVE"));
    QCommandLineOption timeoutOption(QStringList() << QStringLiteral("t") << QStringLiteral("timeout"),
                                     QStringLiteral("Seconds to wait for the service and for puts."),
                                     QStringLiteral("seconds"), QStringLiteral("10"));
    parser.addOption(serviceOption);
    parser.addOption(timeoutOption);
    parser.process(app);

    MasarWindow window(parser.value(serviceOption), parser.value(timeoutOption).toDouble());
    window.show();
    return app.exec();
}
