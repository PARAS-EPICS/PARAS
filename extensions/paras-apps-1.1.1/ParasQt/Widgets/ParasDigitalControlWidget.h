/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ParasDigitalControlWidget.h
 * @brief ParasDigitalControlWidget: a check box writing a binary command PV and
 *        a label showing the status PV (e.g. a power supply's ON/OFF).
 */
#ifndef PARASDIGITALCONTROLWIDGET_H
#define PARASDIGITALCONTROLWIDGET_H
#include "../Core/ParasQtGlobal.h"
#include <QGroupBox>
#include <QString>
#include <QVariant>
class ParasPVManager;
class QCheckBox;
class QLabel;
/** @brief An on/off command and its status in a group box. */
class PARASQT_EXPORT ParasDigitalControlWidget : public QGroupBox {
    Q_OBJECT
public:
    ParasDigitalControlWidget(ParasPVManager *manager,const QString &title,
        const QString &commandPV,const QString &statusPV,
        const QString &offText="OFF",const QString &onText="ON",QWidget *parent=0);
private slots:
    void onValue(const QString &pv,const QVariant &value);
    void onConnection(const QString &pv,bool connected);
    void sendCommand(bool enabled);
private:
    ParasPVManager *m_manager;
    QString m_commandPV,m_statusPV;
    QCheckBox *m_command;
    QLabel *m_status,*m_connection;
    bool m_initializing;
};
#endif
