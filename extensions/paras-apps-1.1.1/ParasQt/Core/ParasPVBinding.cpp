// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasPVBinding.cpp
 * @brief ParasPVBinding implementation: connects to the manager's signals and
 *        forwards those whose PV name matches this binding.
 */
#include "ParasPVBinding.h"
#include "ParasPVManager.h"
/** @brief A binding on `manager` (no PV yet). */
ParasPVBinding::ParasPVBinding(ParasPVManager *manager,QObject *parent)
    : QObject(parent),m_manager(manager),m_connected(false) {
    connectManagerSignals();
}
/** @brief Forward the manager's signals for this PV. */
void ParasPVBinding::connectManagerSignals() {
    if (!m_manager) return;
    connect(m_manager.data(),&ParasPVManager::pvConnectionChanged,this,
        [this](const QString &n,bool c){if(n==m_pvName){m_connected=c;emit connectionChanged(c);}});
    connect(m_manager.data(),&ParasPVManager::pvValueChanged,this,
        [this](const QString &n,const QVariant &v){if(n==m_pvName)emit valueChanged(v);});
    connect(m_manager.data(),&ParasPVManager::pvAlarmChanged,this,
        [this](const QString &n,int s,int st,const QString &m){if(n==m_pvName)emit alarmChanged(s,st,m);});
    connect(m_manager.data(),&ParasPVManager::pvWriteCompleted,this,
        [this](const QString &n,bool ok,const QString &m){if(n==m_pvName)emit writeCompleted(ok,m);});
}
/** @brief The bound PV. */
QString ParasPVBinding::pvName() const{return m_pvName;}
/** @brief Bind PV `name` (registering it). */
void ParasPVBinding::setPVName(const QString &name) {
    const QString n=name.trimmed(); if(m_pvName==n)return;
    m_pvName=n;m_connected=false;emit pvNameChanged(n);emit connectionChanged(false);
    if(m_manager&&!n.isEmpty()){
        m_manager->registerPV(n);
        // Already registered by another widget: no new connection or value
        // signal will come, so pass on the state the manager has now.
        if(m_manager->isConnected(n)){m_connected=true;emit connectionChanged(true);}
        const QVariant v=m_manager->lastValue(n);
        if(v.isValid())emit valueChanged(v);
    }
}
/** @brief True while the PV is connected. */
bool ParasPVBinding::isConnected() const{return m_connected;}
/**
 * @brief Write `value`.
 *
 * @return false when there is no manager or PV, or the write was not sent
 */
bool ParasPVBinding::writeValue(double value) {
    return m_manager&&!m_pvName.isEmpty()&&m_manager->writePV(m_pvName,value);
}
