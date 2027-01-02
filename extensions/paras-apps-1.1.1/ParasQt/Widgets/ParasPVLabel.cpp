// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasPVLabel.cpp
 * @brief ParasPVLabel implementation: each value update becomes the label text.
 */
#include "ParasPVLabel.h"
#include "../Core/ParasPVBinding.h"
/** @brief A label showing "---" until the PV has a value. */
ParasPVLabel::ParasPVLabel(ParasPVManager *manager,QWidget *parent)
    :QLabel(parent),m_binding(new ParasPVBinding(manager,this)) {
    setText("---");setMinimumWidth(100);
    setStyleSheet("font-size:20px;font-weight:bold;color:green;");
    connect(m_binding,&ParasPVBinding::valueChanged,this,
        [this](const QVariant &v){setText(v.toString());});
    connect(m_binding,&ParasPVBinding::connectionChanged,this,[this](bool c){
        setStyleSheet(c?"font-size:20px;font-weight:bold;color:green;"
                       :"font-size:20px;font-weight:bold;color:gray;");
        emit connectionChanged(c);
    });
    connect(m_binding,&ParasPVBinding::alarmChanged,this,
        [this](int s,int st,const QString &m){emit alarmChanged(s,st,m);});
}
/** @brief The PV shown. */
QString ParasPVLabel::pvName() const{return m_binding->pvName();}
/** @brief Show PV `n`. */
void ParasPVLabel::setPVName(const QString &n){
    if(m_binding->pvName()==n)return;m_binding->setPVName(n);emit pvNameChanged(n);
}
