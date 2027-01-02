// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file pvmonitor.cpp
 * @brief PvMonitor implementation: registers the PV with
 *        ParasPVManager::shared() and turns its value and connection signals
 *        into the QEString-style ones the widgets expect. replayCurrentState()
 *        gives a PvMonitor created for a PV already in use the current value at
 *        once.
 */
#include "pvmonitor.h"
#include "ParasPVManager.h"

#include <QTimer>
#include <QVariantMap>
#include <cmath>

/** @brief A monitor of `pvName` on the shared manager (registers it). */
PvMonitor::PvMonitor(QString pvName,QObject *parent)
    : QObject(parent),
      manager(ParasPVManager::shared()),
      pv(pvName.trimmed()),
      floatValue(0.0),
      integerValue(0),
      connected(false),
      decimalAfterPoint(3)
{
    connect(manager, &ParasPVManager::pvValueChanged, this, &PvMonitor::onValue);
    connect(manager, &ParasPVManager::pvConnectionChanged, this, &PvMonitor::onConnection);
    manager->registerPV(pv);

    // Another widget may have registered this PV already: its state will not
    // be signalled again, so pass it on once the caller has connected to us.
    QTimer::singleShot(0, this, [this]() { replayCurrentState(); });
}

/**
 * @brief Take the manager's current state (the PV may have connected before
 *        this monitor existed).
 */
void PvMonitor::replayCurrentState()
{
    if (manager->isConnected(pv) && !connected) onConnection(pv, true);
    const QVariant v = manager->lastValue(pv);
    if (v.isValid() && currentState.isEmpty()) onValue(pv, v);
}

/** @brief A new value: keep it as number, integer and text, and signal it. */
void PvMonitor::onValue(const QString &pvName, const QVariant &value)
{
    if (pvName != pv) return;

    if (value.type() == QVariant::Map) {                 // enum: {index, text}
        integerValue = value.toMap().value(QStringLiteral("index")).toLongLong();
        floatValue = double(integerValue);
    } else {
        bool ok = false;
        const double d = value.toDouble(&ok);
        floatValue = ok ? d : 0.0;
        integerValue = ok ? long(std::llround(d)) : 0;
    }
    currentState = manager->valueText(pv, true);

    // Kept from the QE version: a display low limit below 0.001 (which
    // includes LOPR 0) switches to 10 decimals.
    if(getDisplayLimitLower()<0.001)
    {
        decimalAfterPoint=10;
    }

    emit dataAvailable(currentState, pv);
    emit floatDataAvailable(round(floatValue, decimalAfterPoint));
}

/** @brief Connected or disconnected. */
void PvMonitor::onConnection(const QString &pvName, bool state)
{
    if (pvName != pv) return;
    connected = state;
    emit connectionChanged(pv, state);
}

/** @brief The PV name. */
const QString & PvMonitor::getName()
{
    return pv;
}

/** @brief The value as text (enum state text or number). */
QString & PvMonitor::getCurrentState()
{
    return currentState;
}

/** @brief The value as an integer. */
long PvMonitor::getIntegerValue()
{
    return integerValue;
}

/** @brief The units. */
QString PvMonitor::getUnit()
{
    return manager->units(pv);
}

/** @brief The value rounded to the set number of decimals. */
double PvMonitor::getFloatingValue()
{
    return round(floatValue, decimalAfterPoint);
}

/** @brief The display high limit (HOPR). */
double PvMonitor::getDisplayLimitUpper()
{
    return manager->displayHigh(pv);
}

/** @brief The display low limit (LOPR). */
double PvMonitor::getDisplayLimitLower()
{
    return manager->displayLow(pv);
}

/** @brief The control high limit (DRVH). */
double PvMonitor::getControlLimitUpper()
{
    return manager->controlHigh(pv);
}

/** @brief The control low limit (DRVL). */
double PvMonitor::getControlLimitLower()
{
    return manager->controlLow(pv);
}

/** @brief Set the decimals of getFloatingValue() (positive only). */
void PvMonitor::setDecimalAfterPoint(int num)
{
    if(num>0)
    {
       decimalAfterPoint=num;
    }
}
