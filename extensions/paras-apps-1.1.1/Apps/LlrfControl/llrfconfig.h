// SPDX-License-Identifier: LicenseRef-PARAS
#ifndef LLRFCONFIG_H
#define LLRFCONFIG_H
/**
 * @file llrfconfig.h
 * @brief LlrfControl configuration: llrfcontrol.ini + the table CSV (config/).
 *
 * PV name of (cavity, signal) = [pvmap] "\<cavity>.\<signal>" if given, else
 * \<cavity prefix>\<signal>; a name without "://" gets the default protocol.
 *
 * Binary form (for operators): pack() puts llrfcontrol.ini and every file it
 * names into one llrfcontrol.bin: compressed, scrambled with the key built
 * into the program (LLRFCONTROL_CONFIG_KEY), with a SHA-256 checksum, so it
 * is not readable as text and an edited file is refused. It keeps casual
 * readers and editors out; it is not encryption against someone who has the
 * program and the skill to take it apart (use file permissions for that).
 */
#include <QByteArray>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

/** @brief One cavity: a column of the table. */
struct LlrfCavity {
    QString key;      ///< RFQ
    QString title;    ///< column title
    QString prefix;   ///< LLRF:RFQ:
};

/**
 * @brief One row of the table: section, label, signal, kind of cell, units and
 *        options.
 */
struct LlrfRow {
    QString section, label, signal, kind, units, options;
    /**
     * @brief options (space separated): confirm, nolamp, rbv (shows
     *        \<signal>_RBV), rbv=NAME, labels=OFF|ON, text=Load
     */
    bool flag(const QString &name) const;
    QString option(const QString &name) const;     ///< value of name=value, else empty
    QString readback() const;                      ///< signal shown, if not the written one
};

/**
 * @brief One parameter of the slider windows, as a line of RFControl's "Ao
 *        Channel Settings.csv": name, process PV (shown in the bar: here the
 *        readback), signal PV (written), step size, major and minor interval.
 */
struct LlrfSlider {
    QString signal, label, process;
    double step = 0.1, major = -1, minor = -1;
};

/**
 * @brief A window of the Configure menu: a table like the main one, from its
 *        own file.
 */
struct LlrfConfigureTable {
    QString title;           ///< menu item and window title
    QList<LlrfRow> rows;
};

/** @brief One waveform graph: its signal and title. */
struct LlrfPlot {
    QString signal, title;
};

/**
 * @brief The LlrfControl configuration: cavities, rows, sliders, graphs and
 *        Configure tables, from llrfcontrol.ini and its CSV files or from one
 *        .bin file.
 */
class LlrfConfig
{
public:
    /**
     * @brief path: the configuration directory, its llrfcontrol.ini, or a .bin.
     *
     * A directory with both: the .ini, unless binaryOnly.
     */
    bool load(const QString &path, QString *error, bool binaryOnly = false);
    /**
     * @brief Load the text configuration at configPath and write it as one
     *        binary file.
     */
    static bool pack(const QString &configPath, const QString &binFile, QString *error);
    /** @brief True when the configuration came from a .bin file. */
    bool loadedFromBinary() const { return !m_bundle.isEmpty(); }

    QString pvName(int cavity, const QString &signal) const;
    QStringList allPVs() const;     ///< every PV the window uses, in order

private:
    bool loadRows(const QString &csv, QList<LlrfRow> *rows, QString *error);
    bool readLines(const QString &file, QStringList *lines, QString *error);
    bool loadText(const QString &ini, QString *error);
    QMap<QString, QByteArray> m_bundle;     ///< file name -> contents, when loaded from .bin
    QStringList m_files;                    ///< files read (for pack)
public:

    QString title = "LLRF Control";
    QString protocol = "pva";
    QList<LlrfCavity> cavities;
    QList<LlrfRow> rows;
    QList<LlrfConfigureTable> configure;   ///< [configure] title = rows file
    QList<LlrfSlider> sliders;
    int sliderWindows = 4;               ///< AnalogControlWindows side by side
    bool sliderFollow = true;            ///< windows take the selected cavity's rotators
    double sliderMin = -180, sliderMax = 180;   ///< when the PV gives no DRVL/DRVH
    QList<LlrfPlot> plots;
    QMap<QString, QString> sources;      ///< plot signal -> menu signal choosing its content
    QString timeStep;                    ///< signal with us per sample, or empty
    QMap<QString, QString> references;   ///< plot signal -> scalar signal
    QMap<QString, QString> pvmap;        ///< "SB.PKUP_ROT_PH" -> real PV
    bool showPvNames = false;            ///< command line: tooltips also give PV names
};

#endif
