/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef VACUUMGRAPH_H
#define VACUUMGRAPH_H
/**
 * @file vacuumgraph.h
 * @brief VacuumGraph: the "Vacuum Graph" tab of the LEHIPA console. Reads
 * Database/VacuumSettings.ini (same keys as the QE version):
 *   [General] Gauge_Count
 *   [Gauge_N_Details] Location, Legend_Color, Plot_Line_Thickness, Text_Size,
 *                     Correction_Factor, Correction_Enabled, Pv, UNIT
 *   [Data_Logging] Enabled, Interval (ms), Path
 *   [Plot_Details] Title, Background_Color
 *   [X_Axis_Details] Title, Label_Color, Tick_Rotation, Font_Size, Font_Family, Sub_Grid_Visible
 *   [Y_Axis_Details] Title, Label_Color, Font_Size, Font_Family, Sub_Grid_Visible,
 *                    Minimum_Value, Maximum_Value
 * Plot: time of day against pressure, logarithmic. Right: one reading per
 * gauge in its legend colour. Samples are taken every Interval ms (the last
 * value of each PV) and, if logging is enabled, appended to
 * \<Path>/vacuum_\<yyyyMMdd>.csv.
 */
#include <QWidget>
#include <QVector>
#include <QColor>
#include <QStringList>
#include <QDateTime>

class QLabel;
class QComboBox;
class QTimer;
class QFile;
class VacuumPlot;

/** @brief One vacuum gauge: location, PV, unit and its samples. */
struct VacuumGauge
{
    QString location, pv, unit;
    QColor color;
    int lineWidth = 2;
    int textSize = 16;
    double factor = 1;
    bool correction = false;
    bool connected = false;
    bool hasValue = false;
    double value = 0;              ///< corrected
    QVector<qint64> t;             ///< ms since epoch
    QVector<double> v;
};

/** @brief Pressure trends of the vacuum gauges, with an optional log file. */
class VacuumGraph : public QWidget
{
    Q_OBJECT
public:
    explicit VacuumGraph(const QString &settingsFile, QWidget *parent = 0);
    ~VacuumGraph();
    /** @brief The gauges. */
    const QVector<VacuumGauge> &gauges() const { return m_gauges; }

private slots:
    void sample();
    void onValue(const QString &pv, const QVariant &value);
    void onConnection(const QString &pv, bool connected);
    void setWindowMinutes(int index);
    void toggleLogScale(bool on);

private:
    void readSettings(const QString &file);
    void openLog();
    void refreshReadings();

    QVector<VacuumGauge> m_gauges;
    QVector<QLabel *> m_readings;
    VacuumPlot *m_plot;
    QTimer *m_timer;
    QComboBox *m_window;
    int m_intervalMs;
    bool m_logEnabled;
    QString m_logPath;
    QFile *m_log;
    QDate m_logDate;
    QLabel *m_status;
};

#endif // VACUUMGRAPH_H
