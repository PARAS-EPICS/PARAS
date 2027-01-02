// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file digitalouttest.cpp
 * @brief DigitalOutTest (digitalouttest.h).
 */
#include "digitalouttest.h"
#include<QHBoxLayout>
#include <QDebug>
/** @brief A test window with one output. */
DigitalOutTest::DigitalOutTest(QWidget *parent) : QWidget(parent)
{
dout=new DigitalOut(QString("Test btn"),this);
connect(dout,SIGNAL(stateChanged(bool)),this,SLOT(onStateChange(bool)));
QHBoxLayout *hb=new QHBoxLayout;
hb->addWidget(dout);
setLayout(hb);
}

/** @brief Use PV `pv`. */
void DigitalOutTest::setPv(QString pv)
{
    dout->setVariableNameProperty(pv);
}

/** @brief Normal button (unused). */
void DigitalOutTest::setNormal()
{
    //dout->setButtonType(0);
}

/** @brief Reverse button (unused). */
void DigitalOutTest::setReverse()
{
    //dout->setButtonType(1);
}

/** @brief Print the new state. */
void DigitalOutTest::onStateChange(bool st)
{
    qDebug()<<"State Changed to:="<<st;
}
