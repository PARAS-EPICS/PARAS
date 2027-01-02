// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasPhaseControlWidget.cpp
 * @brief ParasPhaseControlWidget implementation.
 *
 * The slider counts millidegrees (-180000 .. 180000); a held jog button repeats
 * every 150 ms; every target is clamped to -180 .. 180 before it is written.
 */
#include "ParasPhaseControlWidget.h"
#include "../Core/ParasPVManager.h"
#include <QSlider>
#include <QLabel>
#include <QDoubleSpinBox>
#include <QComboBox>
#include <QPushButton>
#include <QTimer>
#include <QGridLayout>
#include <QSignalBlocker>
#include <QVariantMap>
#include <cmath>

/**
 * @brief Phase control of `commandPV` (slider -180..180 deg in millidegrees,
 *        jog and continuous buttons) with the readback of `readbackPV`.
 */
ParasPhaseControlWidget::ParasPhaseControlWidget(ParasPVManager *manager,
 const QString &commandPV,const QString &readbackPV,QWidget *parent)
 : QGroupBox("PHASE / SETPOINT CONTROL",parent),m_manager(manager),
   m_commandPV(commandPV),m_readbackPV(readbackPV),m_direction(0),
   m_internal(false),m_target(0.0),m_readbackValue(0.0),m_haveReadback(false)
{
    m_slider=new QSlider(Qt::Horizontal,this); m_slider->setRange(-180000,180000);
    m_command=new QLabel("-- deg",this); m_readback=new QLabel("-- deg",this);
    m_deviation=new QLabel("-- deg",this); m_connection=new QLabel("IOC DISCONNECTED",this);
    m_step=new QDoubleSpinBox(this); m_step->setRange(0.001,10.0);
    m_step->setDecimals(3); m_step->setValue(0.1); m_step->setSuffix(" deg");
    m_rate=new QComboBox(this); m_rate->addItems(QStringList()<<"BASE"<<"10×"<<"100×");
    QPushButton *apply=new QPushButton("APPLY",this);
    QPushButton *dec=new QPushButton("− DECREASE",this);
    QPushButton *stop=new QPushButton("STOP",this); stop->setObjectName("stopButton");
    QPushButton *inc=new QPushButton("+ INCREASE",this);
    QGridLayout *g=new QGridLayout(this);
    g->addWidget(new QLabel("COMMAND",this),0,0); g->addWidget(m_command,0,1);
    g->addWidget(new QLabel("READBACK",this),0,2); g->addWidget(m_readback,0,3);
    g->addWidget(new QLabel("DEVIATION",this),0,4); g->addWidget(m_deviation,0,5);
    g->addWidget(m_connection,0,6);
    g->addWidget(m_slider,1,0,1,7);
    g->addWidget(m_step,2,0); g->addWidget(m_rate,2,1);
    g->addWidget(dec,2,2,1,2); g->addWidget(stop,2,4); g->addWidget(inc,2,5,1,2);
    g->addWidget(apply,3,6);
    connect(m_slider,&QSlider::valueChanged,this,&ParasPhaseControlWidget::applySlider);
    connect(apply,&QPushButton::clicked,this,[this](){sendTarget(m_slider->value()/1000.0);});
    connect(dec,&QPushButton::pressed,this,[this](){startContinuous(-1);});
    connect(inc,&QPushButton::pressed,this,[this](){startContinuous(1);});
    connect(dec,&QPushButton::released,this,&ParasPhaseControlWidget::stopContinuous);
    connect(inc,&QPushButton::released,this,&ParasPhaseControlWidget::stopContinuous);
    connect(stop,&QPushButton::clicked,this,&ParasPhaseControlWidget::stopContinuous);
    m_timer=new QTimer(this); m_timer->setInterval(150);
    connect(m_timer,&QTimer::timeout,this,&ParasPhaseControlWidget::repeatJog);
    connect(m_manager,&ParasPVManager::pvValueChanged,this,&ParasPhaseControlWidget::onValue);
    connect(m_manager,&ParasPVManager::pvConnectionChanged,this,&ParasPhaseControlWidget::onConnection);
    m_manager->registerPV(m_commandPV); m_manager->registerPV(m_readbackPV);
    QVariant initial=m_manager->lastValue(m_commandPV);
    bool ok=false; double v=initial.toDouble(&ok);
    if(ok && std::isfinite(v)) { m_target=qBound(-180.0,v,180.0); }
    initial=m_manager->lastValue(m_readbackPV); v=initial.toDouble(&ok);
    if(ok && std::isfinite(v)) { m_readbackValue=v; m_haveReadback=true; }
    m_internal=true; m_slider->setValue(qRound(m_target*1000.0)); m_internal=false;
    m_command->setText(QString::number(m_target,'f',3)+" deg");
    if(m_haveReadback) m_readback->setText(QString::number(m_readbackValue,'f',3)+" deg");
    onConnection(m_commandPV,m_manager->isConnected(m_commandPV));
    updateDeviation();
}
/** @brief Show the slider position as the command text. */
void ParasPhaseControlWidget::applySlider(int n) {
    if(!m_internal) m_command->setText(QString::number(n/1000.0,'f',3)+" deg");
}
/** @brief Write the target phase. */
void ParasPhaseControlWidget::sendTarget(double value) {
    if(!std::isfinite(value)) return;
    value=qBound(-180.0,value,180.0);
    if(!m_manager->isConnected(m_commandPV)) { m_connection->setText("COMMAND PV OFFLINE"); return; }
    m_target=value;
    if(!m_manager->writePV(m_commandPV,value)) { m_connection->setText("WRITE REJECTED"); return; }
    m_internal=true; { QSignalBlocker b(m_slider); m_slider->setValue(qRound(value*1000.0)); } m_internal=false;
    m_command->setText(QString::number(value,'f',3)+" deg"); updateDeviation();
}
/** @brief Jog one step (times the rate) in `direction`. */
void ParasPhaseControlWidget::jog(int direction) {
    const double multiplier=direction==0?1.0:std::pow(10.0,m_rate->currentIndex());
    sendTarget(m_target+direction*m_step->value()*multiplier);
}
/** @brief Start jogging continuously in `direction`. */
void ParasPhaseControlWidget::startContinuous(int direction) {
    if(!m_manager->isConnected(m_commandPV)) { stopContinuous(); m_connection->setText("COMMAND PV OFFLINE"); return; }
    if(m_direction && m_direction!=direction) stopContinuous();
    m_direction=direction;
    jog(direction);                 // immediate response on press
    if(m_direction) m_timer->start();
}
/** @brief Stop continuous jogging. */
void ParasPhaseControlWidget::stopContinuous() { m_timer->stop(); m_direction=0; }
/** @brief One continuous jog step. */
void ParasPhaseControlWidget::repeatJog() { if(m_direction) jog(m_direction); }
/** @brief A new command or readback value. */
void ParasPhaseControlWidget::onValue(const QString &pv,const QVariant &value) {
    bool ok=false; double d=value.toDouble(&ok); if(!ok || !std::isfinite(d)) return;
    if(pv==m_readbackPV) {
        m_readbackValue=d; m_haveReadback=true;
        m_readback->setText(QString::number(d,'f',3)+" deg"); updateDeviation();
    } else if(pv==m_commandPV && !m_timer->isActive()) {
        m_target=qBound(-180.0,d,180.0);
        m_internal=true; { QSignalBlocker b(m_slider); m_slider->setValue(qRound(m_target*1000.0)); } m_internal=false;
        m_command->setText(QString::number(d,'f',3)+" deg"); updateDeviation();
    }
}
/** @brief Show the connection state. */
void ParasPhaseControlWidget::onConnection(const QString &pv,bool) {
    if(pv==m_commandPV || pv==m_readbackPV) {
        const bool up=m_manager->isConnected(m_commandPV) && m_manager->isConnected(m_readbackPV);
        m_connection->setText(up?"IOC CONNECTED":"IOC DISCONNECTED");
        if(!m_manager->isConnected(m_commandPV)) stopContinuous();
    }
}
/** @brief Show target minus readback. */
void ParasPhaseControlWidget::updateDeviation() {
    m_deviation->setText(m_haveReadback?QString::number(m_target-m_readbackValue,'f',3)+" deg":"-- deg");
}
