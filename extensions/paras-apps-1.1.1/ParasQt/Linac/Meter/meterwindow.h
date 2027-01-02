/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef METERWINDOW_H
#define METERWINDOW_H
/**
 * @file meterwindow.h
 * @brief MeterWindow: one meter of a meter panel, as on the LEHIPA console:
 *   [A]  Name           [R]     selection bar (A = assign from the list,
 *        value unit              R = release), double-line display
 *   +-------------------------+
 *   |   dial / linear meter   |  MeterGauge, light green
 *   +-------------------------+
 * The list comes from "Ai Channel Settings.csv" through MeterPanel.
 */
#include <QWidget>
#include <QStringList>
#include <QList>

class SelectionBar;
class MeterGauge;
class PvMonitor;

/** @brief A channel a meter can show: name, PV, gauge type and range. */
struct MeterChannel
{
    QString name;          ///< shown in the bar and in the selection list
    QString processPv;     ///< value shown (engineering units)
    QString signalPv;      ///< raw signal (not shown; kept for the tooltip)
    int meterType = 0;     ///< 0 circular, 1 linear
    double major = -1;     ///< <= 0: automatic
    double minor = -1;
};

/** @brief A meter with a selection bar and a gauge. */
class MeterWindow : public QWidget
{
    Q_OBJECT
public:
    MeterWindow(int id, const QList<MeterChannel> &channels, QWidget *parent = 0);

    /** @brief The window id. */
    int id() const { return m_id; }
    /** @brief The channel shown, or "". */
    QString selectedName() const { return m_current >= 0 ? m_channels.at(m_current).name : QString(); }
    void setAllowedCharactersForName(int n);

public slots:
    void select(const QString &name);   ///< as if chosen from the list; empty = release
    void release();

signals:
    void selectionChanged(int id, const QString &name);

protected:
    void paintEvent(QPaintEvent *) override;

private slots:
    void onChosen(int, const QString &name);
    void onRelease();
    void onData(const QString &text, const QString &pv);
    void onConnection(const QString &pv, bool connected);
    void onDisplayChanged(const QString &pv);

private:
    void bind(int index);
    void unbind();
    void applyRange();
    void autoRange(double v);

    int m_id;
    QList<MeterChannel> m_channels;
    int m_current;
    SelectionBar *m_bar;
    MeterGauge *m_gauge;
    PvMonitor *m_pvm;
    bool m_rangeFromPv;
};

#endif // METERWINDOW_H
