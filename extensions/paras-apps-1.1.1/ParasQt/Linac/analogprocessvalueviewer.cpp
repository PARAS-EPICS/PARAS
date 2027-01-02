// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file analogprocessvalueviewer.cpp
 * @brief AnalogProcessValueViewer implementation: takes the PV's PvMonitor from
 *        the factory and shows "value EGU" at each update.
 */
#include "analogprocessvalueviewer.h"
#include<QHBoxLayout>
#include <QDebug>
AnalogProcessValueViewer::AnalogProcessValueViewer(QWidget *parent) : QWidget(parent)
{
   name=new QLabel(this);
   value=new QLabel(this);

   QFont font = QFont(QString("Arial"), 12, QFont::Bold);
   name->setFont(font);
   value->setFont(font);

   QHBoxLayout *hb=new QHBoxLayout;
   hb->addWidget(name);
   hb->addWidget(value);


   setLayout(hb);
}

void AnalogProcessValueViewer::setProcessParameterPV(const QString pvnm)
{
    pvMonitorFactoryInstance= PvMonitorFactory::getInstance();
    pvm=pvMonitorFactoryInstance->getPvMonitor(pvnm);
    connect(pvm,SIGNAL(dataAvailable(QString,QString)),this,SLOT(refreshProcessValue(QString,QString)));
}

void AnalogProcessValueViewer::refreshProcessValue(QString , QString)
{
   valueString=QString("%1 %2").arg(pvm->getFloatingValue()).arg(pvm->getUnit());
   //qDebug()<<"AnalogProcessValueViewer::refreshProcessValue====>"<<valueString;
   if(!isHidden())
   {
    value->setText(valueString);
   }
   emit processValueReady(valueString);
}
