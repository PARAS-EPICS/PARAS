// SPDX-License-Identifier: LicenseRef-PARAS
// AnalogControlWidget implementation: each continuous-button timer tick
// moves the slider by one step and writes it at once (writeNow); the
// motion stops when the display limit (HOPR/LOPR) is reached. (The drive
// limits DRVH/DRVL would be the right stop; see the note in
// incrementSliderValue.)
#include "analogcontrolwidget.h"
#include <QKeyEvent>   // came in through the QE headers before the port
#include <QHBoxLayout>   // came in through the QE headers before the port
#include <QVBoxLayout>   // came in through the QE headers before the port
#include<AnalogControl/analogcontrolconstants.h>
#include <QDebug>
AnalogControlWidget::AnalogControlWidget(int id,QWidget *parent) : QWidget(parent),stepSize(0.001)
{

    /* AnalogControlWidget is a composition of four smaller GUI. Thay are
     * ParasAnalogSlider (was QEAnalogSlider) to control the analog value
     * AnalogProcessValueViewer to view the process value
     * RateSelector to select the rate of continous movement and
     * ContinousButtonsGroupBox to choose the continous up or down of the control signal
     * These four GUI is placed in a layout to create AnalogControlWidget
     */

   //installEventFilter(this);

    id>=0?selfId=id:selfId=-1;


    sl=new ParasAnalogSlider(this);


    sl->setFixedHeight(60);/// read it from a database which is un editable to user
   // sl->setMajorInterval(100);
    //sl->setMinorInterval(50);




    apvw=new AnalogProcessValueViewer(this);
    apvw->hide();

    rs=new RateSelector(this);
    contControl=new  ContinousButtonsGroupBox(this);

    pc=new PreciseControl(selfId,this);
    pc->setFixedWidth(contControl->width());
    connect(this,SIGNAL(scanCode(int)),pc,SLOT(receiveScanCode(int)));





    connect(contControl,SIGNAL(timeOutUp()),this,SLOT(incrementSliderValue()));
    connect(contControl,SIGNAL(timeOutDown()),this,SLOT(decrementSliderValue()));


    connect(apvw,SIGNAL(processValueReady(QString)),this,SIGNAL(processValueChanged()));
    connect(apvw,SIGNAL(processValueReady(QString)),this,SIGNAL(processValueReady(QString)));

    connect(rs,SIGNAL(rateChanged(int)),this,SLOT(onRateChange(int)));

    connect(rs,SIGNAL(rateChanged(int)),contControl,SLOT(receiveTimeIntervalMode(int)));


    connect(rs,SIGNAL(rateChanged(int)),pc,SLOT(receiveTimeIntervalMode(int)));
    connect(pc,SIGNAL(rightMousePressed()),this,SLOT(incrementSliderValue()));
    connect(pc,SIGNAL(pressed()),this,SLOT(decrementSliderValue()));



    QHBoxLayout *hb= new QHBoxLayout;
    hb->addWidget(rs);
    hb->addStretch();
    hb->addWidget(pc);
    hb->addStretch();
    hb->addWidget(contControl);
   // hb->addWidget(apvw);


    QVBoxLayout *vbox0=new QVBoxLayout;

    //vbox0->addWidget(sbar);
   //vbox0->addWidget(apvw);
    vbox0->addWidget(sl);
    vbox0->addLayout(hb);
    vbox0->setMargin(0);
    vbox0->setSpacing(0);

    setLayout(vbox0);

}

void AnalogControlWidget::onRateChange(int mode) // Added this function to tweak the settings of value change in continous mode.
{
    if(mode==AnalogControlConstants::RATE_SLOW)
    {
        stepSize=baseStepSize;
    }
    else if(mode==AnalogControlConstants::RATE_MEDIUM)
    {
      stepSize=10*baseStepSize;
    }
    else
    {
      stepSize=100*baseStepSize;
    }

    this->setToolTip(QString("Current Staep Size %1").arg(stepSize));
   // qDebug()<<"Set Step Size to "<<stepSize<<baseStepSize;
}



void AnalogControlWidget::incrementSliderValue(int n)
{
    sl->setValue(sl->getValue()+n*stepSize);


    sl->writeNow();// This will write the slider value to server

     if(sl->getValue()>=pvm->getDisplayLimitUpper())// it should be pvm->getControlLimitUpper() but that is not working. BUG?
     {
         contControl->clickButton(ContinousButtonsGroupBox::BUTTON_CONT_STOP );
     }
}

void AnalogControlWidget::decrementSliderValue()
{
    sl->setValue(sl->getValue()-stepSize);

    sl->writeNow();// This will write the slider value to server

    if(sl->getValue()<=pvm->getDisplayLimitLower())// it should be pvm->getControlLimitLower() but that is not working. BUG?
    {
        contControl->clickButton(ContinousButtonsGroupBox::BUTTON_CONT_STOP );

    }

}



void AnalogControlWidget::changeSliderValue(int type,double changeAmount)
{
    if(type==INCREMENT)
    {
        sl->setValue(sl->getValue()+changeAmount);

    }
    else
    {
       sl->setValue(sl->getValue()-changeAmount);
    }


    sl->writeNow();// This will write the slider value to server

    if(sl->getValue()<=pvm->getDisplayLimitLower()
                         ||
         sl->getValue()>=pvm->getDisplayLimitUpper()  )// it should be pvm->getControlLimitLower() but that is not working. BUG?
    {
        contControl->clickButton(ContinousButtonsGroupBox::BUTTON_CONT_STOP );

    }

}






void AnalogControlWidget::setAnalogOutControlSignalPvName(const QString & csPvnm)
{
    variablePropertyName=csPvnm;
    this->setObjectName(csPvnm);
    sl->setVariableNameProperty(variablePropertyName);
    sl->setAutoScale(true);
    sl->setContinuousWrite(true);


    if(majorIntervalSize!=-1)
    {
      sl->setMajorInterval(majorIntervalSize);
    }

    if(minorintervalSize!=-1)
    {
        sl->setMinorInterval(minorintervalSize);

    }


}

void AnalogControlWidget::setAnalogOutReadbackSignalPvName(const QString & rbPvnm)
{
    readbackPropertyName=rbPvnm;
    sl->setReadbackNameProperty(readbackPropertyName);
    pvmFactory=PvMonitorFactory::getInstance();
    pvm=pvmFactory->getPvMonitor(readbackPropertyName);
}

void AnalogControlWidget::setAnalogOutProcessPvName(const QString & prPvnm)
{
    processPropertyName=prPvnm;
    apvw->setProcessParameterPV( processPropertyName);


}

void AnalogControlWidget::setAnalogOutProcessName(const QString & prNm)
{
    processName=prNm;
    apvw->setProcessParameterName(processName);
}


void AnalogControlWidget::setStepSize(double stSize)
{
   // It is being set from the parent Widget void AnalogControlWindow::createStackedWidget()

    stepSize=stSize;
    baseStepSize=stSize;
}

void AnalogControlWidget::setMajorInterval(double majIntSize)
{
  majorIntervalSize=majIntSize;


}
void AnalogControlWidget::setMinorInterval(double minIntSize)
{
  minorintervalSize=minIntSize;


}


void AnalogControlWidget::setEnabled(bool state)
{
    contControl->setEnabled(state);
    pc->setEnabled(state);
}

void AnalogControlWidget::setTimeInterval(int )
{
    /// This slot sets the time interval for the continous control  timer. This is connected with the RateSelector's ratechange(int) signal



}




void AnalogControlWidget::acceptKeyPressEvent(QKeyEvent *keyEvent )
{


        if( keyEvent->modifiers()==Qt::ALT ) //keyEvent->key()==Qt::Key_T &&
        {
            //qDebug()<<"Hello";
            incrementSliderValue();
        }

}

void AnalogControlWidget::acceptKeyReleaseEvent(QKeyEvent *keyEvent )
{
//qDebug()<<"Stop Hello"<<keyEvent->text();
        if( keyEvent->key()==Qt::ALT ) //keyEvent->key()==Qt::Key_T &&
        {

            contControl->stopPbclicked();
        }

}
