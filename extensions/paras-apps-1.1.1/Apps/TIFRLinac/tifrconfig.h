/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef TIFRCONFIG_H
#define TIFRCONFIG_H
/**
 * @file tifrconfig.h
 * @brief TIFRLinac settings (tifrlinac.ini).
 *
 * See tifrlinac.ini for every key.
 *
 * PV names come from patterns: {res} is the resonator of a column (M1R1,
 * SB, ...), {row} the row name (AMPER, LOCK, ...). A column named "***" or
 * left empty has no PVs.
 */
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

/** @brief A slider panel: name, set PV pattern, range and step. */
struct TifrSlider {
    QString name;          ///< shown at the left of the panel (LPHS)
    QString setPattern;    ///< setpoint PV pattern, e.g. {res}:LLRF:LPHS_SET
    QString readbackPattern;
    double step = 0.1;     ///< per <-> click
    bool autoScale = true; ///< range from the PV's DRVL/DRVH, else LOPR/HOPR
    double min = 0.0, max = 10.0;
};

/** @brief A toolbar command: name, PV pattern and value. */
struct TifrCommand {
    QString name;          ///< toolbar text (LoopOff)
    QString pvPattern;     ///< with {res}: written for every resonator of the page
    double value = 0.0;
    bool confirm = true;
};

/**
 * @brief The console configuration: title, PV prefix, pages of resonators,
 *        table rows, sliders and commands.
 */
struct TifrConfig {
    QString path;
    QString title = "LINAC MASTER CONTROL STATION";
    QString pvPrefix;                       ///< "pva://", "ca://" or empty
    QString pvPattern = "{res}:LLRF:{row}"; // default PV for a table cell

    QStringList resonators;                 ///< yellow selection bar
    QStringList pageNames;                  ///< LIN1, LIN2
    QMap<QString, QStringList> pages;       ///< page -> table columns

    QStringList valueRows;                  ///< analog readbacks and digital inputs (text)
    QStringList outputRows;                 ///< digital outputs (radio button)
    QMap<QString, QString> rowLabels;       ///< row -> label shown (LOOPMODE -> LOOP)
    QMap<QString, QString> rowPatterns;     ///< row -> PV pattern when not pvPattern

    QList<TifrSlider> sliders;
    int sliderColumns = 2;

    QList<TifrCommand> commands;

    QString pulseOnPattern, pulseOffPattern;
    QString pulseOnDefault = "100", pulseOffDefault = "2000";
    QString pulseOnLabel = "OnTime", pulseOffLabel = "OffTime";

    static TifrConfig load(const QString &iniPath, QString *error);
    static bool isPlaceholder(const QString &res);

    /**
     * @brief Full PV name, or empty for a placeholder column / empty pattern.
     */
    QString expand(const QString &pattern, const QString &res, const QString &row = QString()) const;
    QString cellPV(const QString &row, const QString &res) const;
    /** @brief The label of table row `row` (the row name if none). */
    QString rowLabel(const QString &row) const { return rowLabels.value(row, row); }
};

#endif // TIFRCONFIG_H
