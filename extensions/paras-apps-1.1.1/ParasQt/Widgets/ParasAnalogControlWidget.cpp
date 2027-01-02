// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasAnalogControlWidget.cpp
 * @brief ParasAnalogControlWidget implementation.
 *
 * A setpoint update from the IOC is not shown while the operator is editing the
 * spin box (hasFocus), so their typing is not overwritten.
 */
#include "ParasAnalogControlWidget.h"
#include "../Core/ParasPVManager.h"
#include <QDoubleSpinBox>
#include <QSlider>
#include <QLabel>
#include <QPushButton>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QSignalBlocker>
#include <QKeyEvent>
#include <cmath>

/**
 * @brief A box with a setpoint spin box (`minimum`..`maximum`, `decimals`)
 *        writing `commandPV` and the readback of `readbackPV`.
 */
ParasAnalogControlWidget::ParasAnalogControlWidget(ParasPVManager *manager,
 const QString &title,const QString &commandPV,const QString &readbackPV,
 double minimum,double maximum,const QString &unit,int decimals,QWidget *parent)
 : QGroupBox(title,parent),m_manager(manager),m_commandPV(commandPV),
   m_readbackPV(readbackPV),m_unit(unit),m_minimum(minimum),m_maximum(maximum)
{
    m_setpoint=new QDoubleSpinBox(this);
    m_setpoint->setRange(minimum,maximum); m_setpoint->setDecimals(decimals);
    m_setpoint->setKeyboardTracking(false); m_setpoint->setSuffix(" "+unit);
    m_slider=new QSlider(Qt::Horizontal,this);
    m_slider->setRange(0,10000);
    m_readback=new QLabel("-- "+unit,this);
    m_connection=new QLabel("DISCONNECTED",this);
    QPushButton *apply=new QPushButton("APPLY",this);
    QGridLayout *g=new QGridLayout(this);
    g->addWidget(new QLabel("COMMAND",this),0,0);
    g->addWidget(m_setpoint,0,1);
    g->addWidget(apply,0,2);
    g->addWidget(new QLabel("READBACK",this),1,0);
    g->addWidget(m_readback,1,1);
    g->addWidget(m_connection,1,2);
    g->addWidget(m_slider,2,0,1,3);
    connect(m_slider,&QSlider::valueChanged,this,[this](int n){
        double v=m_minimum+(m_maximum-m_minimum)*n/10000.0;
        m_setpoint->setValue(v);
    });
    connect(m_setpoint,static_cast<void(QDoubleSpinBox::*)(double)>(&QDoubleSpinBox::valueChanged),
        this,[this](double v){
            int n=(m_maximum==m_minimum)?0:int((v-m_minimum)*10000.0/(m_maximum-m_minimum));
            QSignalBlocker b(m_slider); m_slider->setValue(n);
        });
    connect(apply,&QPushButton::clicked,this,&ParasAnalogControlWidget::applyValue);
    connect(m_manager,&ParasPVManager::pvValueChanged,this,&ParasAnalogControlWidget::updateValue);
    connect(m_manager,&ParasPVManager::pvConnectionChanged,this,&ParasAnalogControlWidget::updateConnection);
    m_manager->registerPV(m_commandPV); m_manager->registerPV(m_readbackPV);
    bool ok=false;
    double initial=m_manager->lastValue(m_commandPV).toDouble(&ok);
    if(ok && std::isfinite(initial)) m_setpoint->setValue(initial);
    initial=m_manager->lastValue(m_readbackPV).toDouble(&ok);
    if(ok && std::isfinite(initial))
        m_readback->setText(QString::number(initial,'f',m_setpoint->decimals())+" "+m_unit);
    updateConnection(m_commandPV,m_manager->isConnected(m_commandPV));
}
/** @brief Write the setpoint (if the command PV is connected). */
void ParasAnalogControlWidget::applyValue() {
    if(!m_manager || !m_manager->isConnected(m_commandPV)) {
        m_connection->setText("COMMAND PV OFFLINE"); return;
    }
    m_manager->writePV(m_commandPV,m_setpoint->value());
}
/** @brief Show a new readback. */
void ParasAnalogControlWidget::updateValue(const QString &pv,const QVariant &value) {
    if(pv==m_readbackPV) {
        bool ok=false; double v=value.toDouble(&ok);
        if(ok && std::isfinite(v)) m_readback->setText(QString::number(v,'f',m_setpoint->decimals())+" "+m_unit);
    } else if(pv==m_commandPV && !m_setpoint->hasFocus()) {
        bool ok=false; double v=value.toDouble(&ok);
        if(ok && std::isfinite(v)) m_setpoint->setValue(v);
    }
}
/** @brief Show the connection state. */
void ParasAnalogControlWidget::updateConnection(const QString &pv,bool connected) {
    if(pv==m_commandPV || pv==m_readbackPV)
        m_connection->setText((m_manager->isConnected(m_commandPV) &&
            m_manager->isConnected(m_readbackPV))?"CONNECTED":"DISCONNECTED");
}
