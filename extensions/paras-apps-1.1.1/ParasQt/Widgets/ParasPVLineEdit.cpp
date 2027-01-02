// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasPVLineEdit.cpp
 * @brief ParasPVLineEdit implementation. m_updatingFromPV marks text set from a
 *        PV update, so an update is never written back to the IOC as if typed.
 */
#include "ParasPVLineEdit.h"
#include "../Core/ParasPVBinding.h"
#include <QDoubleValidator>
/** @brief A numeric entry that writes its PV on Enter. */
ParasPVLineEdit::ParasPVLineEdit(ParasPVManager *manager,QWidget *parent)
    :QLineEdit(parent),m_binding(new ParasPVBinding(manager,this)),m_updatingFromPV(false) {
    setPlaceholderText("Enter numeric PV value");setValidator(new QDoubleValidator(this));
    connect(m_binding,&ParasPVBinding::valueChanged,this,[this](const QVariant &v){
        m_updatingFromPV=true;setText(v.toString());m_updatingFromPV=false;
    });
    connect(m_binding,&ParasPVBinding::connectionChanged,this,[this](bool c){
        setStyleSheet(c?"QLineEdit { background-color:#e8f5e9; }"
                       :"QLineEdit { background-color:#eeeeee; }");
        emit connectionChanged(c);
    });
    connect(m_binding,&ParasPVBinding::writeCompleted,this,[this](bool ok,const QString &m){
        setToolTip(ok?"Write successful":"Write failed: "+m);emit writeCompleted(ok,m);
    });
    connect(this,&QLineEdit::editingFinished,this,[this](){
        if(m_updatingFromPV)return;
        bool ok=false;double v=text().toDouble(&ok);
        if(!ok){setToolTip("Invalid numeric value");return;}
        if(!m_binding->writeValue(v))setToolTip("Write request rejected");
    });
}
/** @brief The PV. */
QString ParasPVLineEdit::pvName() const{return m_binding->pvName();}
/** @brief Use PV `n`. */
void ParasPVLineEdit::setPVName(const QString &n){
    if(m_binding->pvName()==n)return;m_binding->setPVName(n);emit pvNameChanged(n);
}
