/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARASPVBINDING_H
#define PARASPVBINDING_H
#include "ParasQtGlobal.h"
#include <QObject>
#include <QString>
#include <QVariant>
#include <QPointer>
class ParasPVManager;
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
