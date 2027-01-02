/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ParasPVBinding.h
 * @brief ParasPVBinding: one PV for one widget.
 *
 * Set pvName and the binding registers it with the manager and re-emits only
 * that PV's signals (value, connection, alarm, write result), so a widget need
 * not filter by name. ParasPVLabel and ParasPVLineEdit are built on it.
 */
#ifndef PARASPVBINDING_H
#define PARASPVBINDING_H
#include "ParasQtGlobal.h"
#include <QObject>
#include <QString>
#include <QVariant>
#include <QPointer>
class ParasPVManager;
/**
 * @brief One PV of a ParasPVManager for one widget: its name, connection and
 *        value as signals.
 */
class PARASQT_EXPORT ParasPVBinding : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString pvName READ pvName WRITE setPVName NOTIFY pvNameChanged)
public:
    explicit ParasPVBinding(ParasPVManager *manager,QObject *parent=0);
    QString pvName() const;
    void setPVName(const QString &name);
    bool isConnected() const;
    bool writeValue(double value);
signals:
    void pvNameChanged(const QString &name);
    void connectionChanged(bool connected);
    void valueChanged(const QVariant &value);
    void alarmChanged(int severity,int status,const QString &message);
    void writeCompleted(bool success,const QString &message);
private:
    void connectManagerSignals();
    QPointer<ParasPVManager> m_manager;
    QString m_pvName;
    bool m_connected;
};
#endif
