// SPDX-License-Identifier: LicenseRef-PARAS
#ifndef ADDAPANEL_H
#define ADDAPANEL_H
/**
 * @file addapanel.h
 * @brief AddaPanel: the operator panel of the adda IOC's control loop
 *        (iocs/adda, Developers Guide Module 6, episode 6 part 2).
 *
 * Records $(P), e.g. adda:. LOOP On/Off, SP/KP/KI as ParasPVLineEdit,
 * PV/OUT/ERR and the loop's own timing as ParasPVLabel (value, units, alarm
 * colour), the last second of the loop (TRACE) in a TrendView with the
 * setpoint. The IOC's reason for a refused write (a WRITE alarm message) shows
 * under the trend. One ParasPVManager for all PVs.
 */
#include <QWidget>
class ParasPVManager;
class QLabel;
class TrendView;
/**
 * @brief The ADDA panel: PID loop settings, timing statistics and the trend of
 *        the process value.
 */
class AddaPanel : public QWidget
{
    Q_OBJECT
public:
    AddaPanel(ParasPVManager *pvs, const QString &prefix, QWidget *parent = nullptr);
    static QStringList pvNames();      ///< every record the panel uses (for tests)
private:
    QString pv(const char *name) const { return m_prefix + name; }
    void onValue(const QString &name, const QVariant &value);
    void onAlarm(const QString &name, int severity, int status, const QString &message);
    void onWrite(const QString &name, bool ok, const QString &message);
    ParasPVManager *m_pvs;
    QString m_prefix;                   ///< "pva://adda:"
    TrendView *m_trend;
    QLabel *m_message;
};
#endif
