// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file digitalinwidget.cpp
 * @brief DigitalInWidget implementation: one PvMonitor per PV, the label is
 *        refreshed when one of them changes.
 */
#include "digitalinwidget.h"
#include<pvmonitorfactory.h>
#include<pvmonitor.h>
#include<QHBoxLayout>
/** @brief A widget for `count` digital input PVs named in `pvnmList`. */
DigitalInWidget::DigitalInWidget(int count,const QStringList & pvnmList,QWidget *parent) : QWidget(parent)
{
    pvCount=count;/// Count of pv
    diPvNameList=pvnmList;

    displayLabel=new QLabel(this);
    QHBoxLayout *hb = new QHBoxLayout;
    hb->addWidget(displayLabel);

    PvMonitorFactory *pvMonitorFactory=PvMonitorFactory::getInstance();


     for(int i=0;i<diPvNameList.size();++i)

     {
         PvMonitor *pvm=pvMonitorFactory->getPvMonitor(diPvNameList.at(i));//new PvMonitor(pvnm,this);
         connect(pvm,SIGNAL(dataAvailable(QString,QString)),this,SLOT(updateData(QString,QString)));
         pvMonitorList<<pvm;
     }

     dataString=QString("%1\n%2");

     setLayout(hb);

}

 /**
  * @brief A new value of one of the PVs.
  *
  * @note The formatted text is discarded (the result of arg() is not kept), so nothing changes.
  */
 void DigitalInWidget::updateData(QString /*val*/,QString nm)
 {
     if(diPvNameList.indexOf(nm)==1 || diPvNameList.indexOf(nm)==2)
     {
       dataString.arg(pvMonitorList.at(1)->getCurrentState()).arg(pvMonitorList.at(2)->getCurrentState());
     }

 }
