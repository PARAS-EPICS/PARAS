/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef LTSEDITOR_H
#define LTSEDITOR_H
/**
 * @file ltseditor.h
 * @brief LtsEditor: the "LTS" tab (LEHIPA Timing System) beside "Sliders".
 * A grid of setpoints and readbacks from Settings.ini:
 *   LTS_EDITOR_TOOLTIP=...               tab tooltip
 *   LTS_COLUMNS="On time, Delay"         column titles
 *   LTS_ROW_COUNT=n
 *   LTS_ROW_\<r>_NAME=Ch1-RFPI
 *   LTS_ROW_\<r>_COL_\<c>_SET=\<pv>         written when Enter is pressed
 *   LTS_ROW_\<r>_COL_\<c>_RB=\<pv>          readback shown beside it (optional)
 * A cell without a SET PV is left empty.
 */
#include <QWidget>

/**
 * @brief An editor of the LTS (low-level timing) PVs listed in the settings.
 */
class LtsEditor : public QWidget
{
    Q_OBJECT
public:
    explicit LtsEditor(const QString &settingsFile, QWidget *parent = 0);
    /** @brief The tooltip text. */
    QString toolTipText() const { return m_tooltip; }
    /** @brief True when no PVs are configured. */
    bool isEmpty() const { return m_rows == 0; }
signals:
    void message(const QString &text);
private:
    QString m_tooltip;
    int m_rows;
};

#endif // LTSEDITOR_H
