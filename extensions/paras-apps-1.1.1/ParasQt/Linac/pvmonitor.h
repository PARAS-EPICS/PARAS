/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PVMONITOR_H
#define PVMONITOR_H

/**
 * @file pvmonitor.h
 * @brief PvMonitor: one monitored PV, with the API the LINAC widgets were
 *        written against (it used to wrap QEFramework's QEString).
 *
 * It now runs on the PARAS native client through ParasPVManager::shared().
 *
 *   dataAvailable(text, pv)   text as QEString gave it: enum state text, or
 *                             the value with the PV's precision and " EGU"
 *   floatDataAvailable(v)     the value rounded to setDecimalAfterPoint()
 *   connectionChanged(pv, c)
 */
#include <QObject>
#include <QString>
#include <QVariant>
#include <qmath.h>

class ParasPVManager;

/**
 * @brief One PV for the linac widgets: value, state text, units and limits,
 *        with Qt signals (over ParasPVManager).
 */
class PvMonitor : public QObject
{
    Q_OBJECT
public:
    explicit PvMonitor(QString pvName, QObject *parent = 0);
    const QString & getName();
    QString &  getCurrentState();
    QString getUnit();
    double  getFloatingValue();
    long getIntegerValue();

    double getDisplayLimitUpper();
    double getDisplayLimitLower();
    double getControlLimitUpper();
    double getControlLimitLower();

    /** @brief True while connected. */
    bool isConnected() const { return connected; }
    void setDecimalAfterPoint(int );

    /** @brief round number n to d decimal points */
    inline double round(double n, unsigned d)
    {
          return floor(n * pow(10., d) + .5) / pow(10., d);
    }

signals:
void dataAvailable(const QString& data,QString pv );
void floatDataAvailable(const float& data);
void connectionChanged(const QString &,bool);// Iff connected then true , if not connected then false

private slots:
void onValue(const QString &pvName, const QVariant &value);
void onConnection(const QString &pvName, bool state);

private:
    void replayCurrentState();

    ParasPVManager *manager;
    QString pv,currentState;
    double floatValue;
    long integerValue;
    bool connected;
    int decimalAfterPoint;
};

#endif // PVMONITOR_H
