/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ParasPVLabel.h
 * @brief ParasPVLabel: a QLabel that shows a PV's value (readback display).
 */
#ifndef PARASPVLABEL_H
#define PARASPVLABEL_H
#include "ParasQtGlobal.h"
#include <QLabel>
class ParasPVManager;
class ParasPVBinding;
/** @brief A label showing a PV's value. */
class PARASQT_EXPORT ParasPVLabel : public QLabel {
    Q_OBJECT
    Q_PROPERTY(QString pvName READ pvName WRITE setPVName NOTIFY pvNameChanged)
public:
    explicit ParasPVLabel(ParasPVManager *manager,QWidget *parent=0);
    QString pvName() const;
    void setPVName(const QString &name);
signals:
    void pvNameChanged(const QString &name);
    void connectionChanged(bool connected);
    void alarmChanged(int severity,int status,const QString &message);
private:
    ParasPVBinding *m_binding;
};
#endif
