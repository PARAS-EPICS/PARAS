/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ParasPVLineEdit.h
 * @brief ParasPVLineEdit: a QLineEdit bound to a PV: shows the value and writes
 *        what the operator types when editing is finished (Enter or focus out).
 */
#ifndef PARASPVLINEEDIT_H
#define PARASPVLINEEDIT_H
#include "ParasQtGlobal.h"
#include <QLineEdit>
class ParasPVManager;
class ParasPVBinding;
/** @brief A numeric entry bound to a PV. */
class PARASQT_EXPORT ParasPVLineEdit : public QLineEdit {
    Q_OBJECT
    Q_PROPERTY(QString pvName READ pvName WRITE setPVName NOTIFY pvNameChanged)
public:
    explicit ParasPVLineEdit(ParasPVManager *manager,QWidget *parent=0);
    QString pvName() const;
    void setPVName(const QString &name);
signals:
    void pvNameChanged(const QString &name);
    void connectionChanged(bool connected);
    void writeCompleted(bool success,const QString &message);
private:
    ParasPVBinding *m_binding;
    bool m_updatingFromPV;
};
#endif
