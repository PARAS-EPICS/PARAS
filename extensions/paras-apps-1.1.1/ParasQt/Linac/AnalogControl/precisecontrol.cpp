// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file precisecontrol.cpp
 * @brief PreciseControl implementation.
 */
#include "precisecontrol.h"
#include<QHBoxLayout>
#include<QEvent>
#include<QMouseEvent>
#include<QKeyEvent>
#include<QDebug>
#include<AnalogControl/analogcontrolconstants.h>
PreciseControl::PreciseControl(int id,QWidget *parent) : QWidget(parent)
{
    /*
     * Parent Class is Analog Control Widget.
     *
     */

    id>=0?btnId=id:btnId=-1;

    installEventFilter(this);

    fontSize=10;
    fontWeight=90;
    font=QFont("Arial",fontSize,fontWeight);

    DEFAULT_STYLE_SHEET = QString("color:rgb(100, 100, 100);background-color:rgb(224, 100, 0);");



    pb=new QPushButton(QString("<=>"),this);
    pb->setAutoRepeat(true);
    pb->setShortcut(Qt::Key_R);
    pb->setStyleSheet(DEFAULT_STYLE_SHEET);
    setButtonTextColor(0,255,255);
   // QString stylesheet_Modified=DEFAULT_STYLE_SHEET.replace("color:rgb(100, 100, 100)","color:rgb(0, 0, 255)");
   // pb->setStyleSheet(stylesheet_Modified);

    int rateBoxHeight =20;
    int fixedWidthVal=50;

    pb->setFixedSize(fixedWidthVal,rateBoxHeight);




/// Setting up layout.
    QHBoxLayout *rateHBox=new QHBoxLayout;
    rateHBox->addWidget(pb);

    setLayout(rateHBox);


   connect(pb,SIGNAL(pressed()),this,SIGNAL(pressed()));
   connect(pb,SIGNAL(released()),this,SIGNAL(released()));

    connect(pb,SIGNAL(pressed()),this,SLOT(onLeftMousePressed()));
    connect(pb,SIGNAL(released()),this,SLOT(onLeftMouseReleased()));





           // connect(this,SIGNAL(leftMousePressed()),this,SLOT(onLeftMousePressed()));
          //  connect(this,SIGNAL(leftMouseReleased()),this,SLOT(onLeftMouseReleased()));

    connect(this,SIGNAL(rightMousePressed()),this,SLOT(onRightMousePressed()));
    connect(this,SIGNAL(rightMouseReleased()),this,SLOT(onRightMouseReleased()));

    timeInterval=AnalogControlConstants::SLOW_RATE_TIME_INTERVAL;
    rightBtnTimer=new QTimer(this);
    connect(rightBtnTimer,SIGNAL(timeout()),this,SLOT(onTimerTimeout()));



}

void PreciseControl::receiveScanCode(int num)
{
    if(btnId==0)
    {
        //qDebug()<<" Precise Button:"<<btnId<<" Received Scan Code:"<<num;


    }

}


void PreciseControl::onTimerTimeout()
{
emit rightMousePressed();
}


void PreciseControl::onRightMousePressed()
{
    if(!rightBtnTimer->isActive())
    {
        pb->setText(QString(">>>"));
        rightBtnTimer->start(timeInterval);
    }



}

void PreciseControl::onLeftMousePressed()
{
    pb->setText(QString("<<<"));

}

void PreciseControl::onRightMouseReleased()
{
    if(rightBtnTimer->isActive())
    {
    pb->setText(QString("<=>"));
    rightBtnTimer->stop();
    }


}

void PreciseControl::onLeftMouseReleased()
{
pb->setText(QString("<=>"));

}


void PreciseControl::receiveTimeIntervalMode(int mode)
{


    if(mode==AnalogControlConstants::RATE_SLOW)
    {
        timeInterval=AnalogControlConstants::SLOW_RATE_TIME_INTERVAL;
    }
    else if(mode==AnalogControlConstants::RATE_MEDIUM)
    {
        timeInterval=AnalogControlConstants::MEDIUM_RATE_TIME_INTERVAL;
    }
    else
    {
        timeInterval=AnalogControlConstants::FAST_RATE_TIME_INTERVAL;
    }

    pb->setAutoRepeatInterval(timeInterval);



}



void PreciseControl::setButtonTextColor(int r,int g,int b)
{
    QString str=QString("color:rgb(%1, %2, %3)").arg(r).arg(g).arg(b);
    QString stylesheet_Modified=DEFAULT_STYLE_SHEET.replace(QString("color:rgb(100, 100, 100)"),str);
   // qDebug()<<"************"<<stylesheet_Modified;

    pb->setStyleSheet(stylesheet_Modified);
}




bool PreciseControl::eventFilter(QObject *, QEvent *event) // QObject * obj
{



    if(event->type() == QEvent::MouseButtonPress ||
                        QEvent::MouseButtonRelease
                         )
    {

    QMouseEvent *mouseEvent = static_cast<QMouseEvent*>(event);
    if(event->type() == QEvent::MouseButtonPress &&
                        mouseEvent->button()==Qt::RightButton )
     {


            emit rightMousePressed();
            return true;
     }
    else if(event->type() == QEvent::MouseButtonRelease &&
            mouseEvent->button()==Qt::RightButton )
    {
            emit rightMouseReleased();
            return true;
    }


    if(event->type() == QEvent::MouseButtonPress &&
                        mouseEvent->button()==Qt::LeftButton )
     {


            emit leftMousePressed();
            return true;
     }
    else if(event->type() == QEvent::MouseButtonRelease &&
            mouseEvent->button()==Qt::LeftButton )
    {
            emit leftMouseReleased();
            return true;
    }



return false;
   }
  else if(event->type() == QEvent::KeyRelease  )
    {
         qDebug()<<" Precise Button calling";
        QKeyEvent *keyEvent = static_cast<QKeyEvent*>(event);

     if(keyEvent->type() == QEvent::KeyRelease )
        {
          if(keyEvent->nativeScanCode()==37)
          {

              emit rightMousePressed();
              return true;
          }
        }


    }

return false;
  }


