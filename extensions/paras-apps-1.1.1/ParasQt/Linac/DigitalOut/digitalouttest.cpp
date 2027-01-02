// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file digitalouttest.cpp
 * @brief DigitalOutTest (digitalouttest.h).
 */
#include "digitalouttest.h"
#include<QHBoxLayout>
#include <QDebug>
DigitalOutTest::DigitalOutTest(QWidget *parent) : QWidget(parent)
{
dout=new DigitalOut(QString("Test btn"),this);
connect(dout,SIGNAL(stateChanged(bool)),this,SLOT(onStateChange(bool)));
QHBoxLayout *hb=new QHBoxLayout;
hb->addWidget(dout);
setLayout(hb);
}

void DigitalOutTest::setPv(QString pv)
{
    dout->setVariableNameProperty(pv);
}

void DigitalOutTest::setNormal()
{
    //dout->setButtonType(0);
}

void DigitalOutTest::setReverse()
{
    //dout->setButtonType(1);
}

void DigitalOutTest::onStateChange(bool st)
{
    qDebug()<<"State Changed to:="<<st;
}
