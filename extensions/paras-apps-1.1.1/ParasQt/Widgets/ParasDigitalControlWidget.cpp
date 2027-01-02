// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasDigitalControlWidget.cpp
 * @brief ParasDigitalControlWidget implementation.
 *
 * While the widget sets its check box from the first value (m_initializing), no
 * command is sent, so opening a panel never switches a device.
 */
#include "ParasDigitalControlWidget.h"
#include "../Core/ParasPVManager.h"
#include <QCheckBox>
#include <QLabel>
#include <QHBoxLayout>
#include <QSignalBlocker>
#include <QVariantMap>

/**
 * @brief A box with a check box writing `commandPV` and the state of
 *        `statusPV`.
 */
ParasDigitalControlWidget::ParasDigitalControlWidget(ParasPVManager *manager,
 const QString &title,const QString &commandPV,const QString &statusPV,
 const QString &offText,const QString &onText,QWidget *parent)
 :QGroupBox(title,parent),m_manager(manager),m_commandPV(commandPV),
  m_statusPV(statusPV),m_initializing(true)
{
    m_command=new QCheckBox(onText,this);
    m_status=new QLabel("UNKNOWN",this);
    m_connection=new QLabel("DISCONNECTED",this);
    QHBoxLayout *h=new QHBoxLayout(this);
    h->addWidget(new QLabel(offText+" / "+onText,this)); h->addWidget(m_command);
    h->addStretch(); h->addWidget(new QLabel("READBACK:",this));
    h->addWidget(m_status); h->addWidget(m_connection);
    connect(m_command,&QCheckBox::toggled,this,&ParasDigitalControlWidget::sendCommand);
    connect(m_manager,&ParasPVManager::pvValueChanged,this,&ParasDigitalControlWidget::onValue);
    connect(m_manager,&ParasPVManager::pvConnectionChanged,this,&ParasDigitalControlWidget::onConnection);
    m_manager->registerPV(m_commandPV); m_manager->registerPV(m_statusPV);
    m_initializing=false;
    QVariant cached=m_manager->lastValue(m_statusPV);
    QVariantMap e=cached.toMap();
    int n=e.contains("index")?e.value("index").toInt():cached.toInt();
    QString t=e.value("text").toString();
    if(t.isEmpty() && cached.isValid()) t=n?m_command->text():"OFF";
    if(!t.isEmpty()) m_status->setText(t);
    cached=m_manager->lastValue(m_commandPV); e=cached.toMap();
    n=e.contains("index")?e.value("index").toInt():cached.toInt();
    if(cached.isValid()) { QSignalBlocker b(m_command); m_command->setChecked(n!=0); }
    onConnection(m_commandPV,m_manager->isConnected(m_commandPV));
}
/** @brief Write the check box state (not while starting up). */
void ParasDigitalControlWidget::sendCommand(bool enabled) {
    if(m_initializing) return;
    if(!m_manager->isConnected(m_commandPV)) {
        QSignalBlocker b(m_command); m_command->setChecked(!enabled);
        m_connection->setText("COMMAND PV OFFLINE"); return;
    }
    m_manager->writePV(m_commandPV,enabled?1.0:0.0);
}
/** @brief Show a new state. */
void ParasDigitalControlWidget::onValue(const QString &pv,const QVariant &value) {
    QVariantMap e=value.toMap(); int n=e.contains("index")?e.value("index").toInt():value.toInt();
    if(pv==m_statusPV) {
        QString t=e.value("text").toString();
        if(t.isEmpty()) t=n?"ON":"OFF";
        m_status->setText(t);
    } else if(pv==m_commandPV) {
        QSignalBlocker b(m_command); m_command->setChecked(n!=0);
    }
}
/** @brief Show the connection state. */
void ParasDigitalControlWidget::onConnection(const QString &pv,bool) {
    if(pv==m_commandPV || pv==m_statusPV)
        m_connection->setText(m_manager->isConnected(m_commandPV) &&
            m_manager->isConnected(m_statusPV)?"CONNECTED":"DISCONNECTED");
}
