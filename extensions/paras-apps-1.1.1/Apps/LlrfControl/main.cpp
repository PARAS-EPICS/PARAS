// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief LlrfControl [CONFIG]                 CONFIG: config directory, llrfcontrol.ini or llrfcontrol.bin
 * LlrfControl --cavity SB [CONFIG]     start with that station selected
 * LlrfControl --pack [CONFIG] [-o FILE]   write the configuration as one binary
 *                                      file (default llrfcontrol.bin next to the .ini)
 * LlrfControl --list-pvs [CONFIG]      print every PV name it uses, and exit
 * LlrfControl --show-pv-names [CONFIG] tooltips also give the PV names
 *
 * Default CONFIG: ./config, else config/ next to the program, else the source
 * folder's config/ (built in). In a directory, llrfcontrol.ini is read if it is
 * there, else llrfcontrol.bin.
 *
 * Built with CONFIG+=llrf_binary_only (the operators' build): only a .bin is
 * read (./llrfcontrol.bin, else next to the program, else config/ next to it),
 * and --pack, --list-pvs and --show-pv-names are not available.
 *
 * Finds IOCs with the EPICS_PVA_* (and EPICS_CA_*) environment, as any client.
 */
#include "llrfconfig.h"
#include "llrfwindow.h"
#include "ParasPVManager.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QStringList>

#include <cstdio>

namespace {

/**
 * @brief Remove `option` and its value from `args`.
 *
 * @return the value, or ""
 */
QString takeValue(QStringList &args, const QString &option)
{
    const int i = args.indexOf(option);
    if (i < 0) return QString();
    const QString v = args.value(i + 1);
    if (i + 1 < args.size()) args.removeAt(i + 1);
    args.removeAt(i);
    return v;
}

/**
 * @brief Report an error on stderr and, with a GUI, in a message box.
 *
 * @return false
 */
bool fail(bool gui, const QString &text)
{
    std::fprintf(stderr, "LlrfControl: %s\n", qPrintable(text));     // always, for logs
    if (gui) QMessageBox::critical(nullptr, "LlrfControl", text);
    return false;
}

} // namespace

/**
 * @brief LlrfControl: load the configuration (or pack it into a .bin) and show
 *        the window.
 */
int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QStringList args = app.arguments();
    args.removeFirst();
    const QString cavity = takeValue(args, "--cavity");
    const QDir appDir(QCoreApplication::applicationDirPath());

#ifdef LLRFCONTROL_BINARY_ONLY
    for (const QString &a : args)
        if (a.startsWith("--")) {
            fail(true, a + " is not available in this build");
            return 1;
        }
    QString path = args.value(0);
    if (path.isEmpty()) {
        for (const QString &p : {QString("llrfcontrol.bin"), appDir.filePath("llrfcontrol.bin"),
                                 appDir.filePath("config/llrfcontrol.bin")})
            if (QFileInfo(p).exists()) { path = p; break; }
        if (path.isEmpty()) path = "llrfcontrol.bin";
    }
    const bool binaryOnly = true, list = false, showNames = false;
#else
    const bool pack = args.removeAll("--pack") > 0;
    const QString packOut = takeValue(args, "-o");
    const bool list = args.removeAll("--list-pvs") > 0;
    const bool showNames = args.removeAll("--show-pv-names") > 0;
    const bool binaryOnly = false;
    QString path = args.value(0);
    if (path.isEmpty()) {
        path = "config";
        if (!QFileInfo(path).exists())
            path = appDir.filePath("config");
#ifdef LLRFCONTROL_CONFIG_DIR
        if (!QFileInfo(path).exists())
            path = LLRFCONTROL_CONFIG_DIR;
#endif
    }
    if (pack) {
        const QFileInfo in(path);
        const QString out = !packOut.isEmpty() ? packOut
            : (in.isDir() ? QDir(path).filePath("llrfcontrol.bin") : in.absoluteDir().filePath("llrfcontrol.bin"));
        QString error;
        if (!LlrfConfig::pack(path, out, &error)) {
            fail(false, error);
            return 1;
        }
        std::printf("wrote %s\n", qPrintable(out));
        return 0;
    }
#endif

    LlrfConfig config;
    QString error;
    if (!config.load(path, &error, binaryOnly)) {
        fail(!list, "Configuration: " + error);
        return 1;
    }
    if (list) {
        for (const QString &pv : config.allPVs())
            std::printf("%s\n", qPrintable(pv));
        return 0;
    }
    config.showPvNames = showNames;

    LlrfWindow window(ParasPVManager::shared(), config);
    if (!cavity.isEmpty()) window.selectCavityByKey(cavity);
    window.resize(1600, 950);
    window.showMaximized();
    return app.exec();
}
