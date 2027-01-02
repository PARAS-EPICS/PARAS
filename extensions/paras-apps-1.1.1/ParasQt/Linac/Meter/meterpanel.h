/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef METERPANEL_H
#define METERPANEL_H
/**
 * @file meterpanel.h
 * @brief MeterPanel: a column of MeterWindows beside the table (the LEHIPA console
 * shows two panels of four). The channel list is "Ai Channel Settings.csv":
 *   Process Parameter Name, Process PV, Signal PV, meter type (0 circular,
 *   1 linear), major interval, minor interval      (-1 = automatic)
 * Settings.ini:
 *   METER_WINDOWS_PER_PANEL=4
 *   METER_PANEL_WIDTH, METER_WINDOW_HEIGHT
 *   METER_SELECTIONBAR_ALLOWED_CHARACTER_FOR_NAME
 *   METER_PANEL_\<p>_WINDOW_\<w>=\<name>     what each meter shows at start
 * The operator's later choices are remembered per user (QSettings
 * "LEHIPA"/"LEHIPA_GUI") and take precedence over the defaults.
 */
#include <QWidget>
#include <QList>
#include "meterwindow.h"

/** @brief A row of meter windows. */
class MeterPanel : public QWidget
{
    Q_OBJECT
public:
    explicit MeterPanel(int panelId, QWidget *parent = 0);
    static QList<MeterChannel> readChannels(const QString &csvPath, QString *error = 0);
    /** @brief The number of windows. */
    int windowCount() const { return m_windows.size(); }

public slots:
    void resetToDefaults();

private slots:
    void remember(int window, const QString &name);

private:
    int m_panel;
    QList<MeterWindow *> m_windows;
    QStringList m_defaults;
};

#endif // METERPANEL_H
