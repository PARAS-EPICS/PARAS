// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file analogcontrolwidget.cpp
 * @brief AnalogControlWidget implementation: each continuous-button timer tick
 *        moves the slider by one step and writes it at once (writeNow); the
 *        motion stops at the drive limits DRVH/DRVL (display limits HOPR/LOPR
 *        when the record has no drive range), and a step never goes past them.
 */
#include "analogcontrolwidget.h"
#include <QKeyEvent>   // came in through the QE headers before the port
#include <QHBoxLayout>   // came in through the QE headers before the port
#include <QVBoxLayout>   // came in through the QE headers before the port
#include<AnalogControl/analogcontrolconstants.h>
#include <QDebug>
/**
 * @brief The control of one parameter: slider, process value, continuous
 *        buttons and rate selector.
 */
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

/** @brief Use change rate `mode` (step size and repeat interval). */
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



/**
 * @brief The range a continuous move may use: the record's drive limits
 *        (DRVH/DRVL, control.limitHigh/Low), or its display limits (HOPR/LOPR)
 *        when it has no drive range (DRVH == DRVL), as EPICS ao does.
 */
void AnalogControlWidget::driveRange(double& lower, double& upper)
{
    lower = pvm->getControlLimitLower();
    upper = pvm->getControlLimitUpper();
    if(!(upper > lower))
    {
        lower = pvm->getDisplayLimitLower();
        upper = pvm->getDisplayLimitUpper();
    }
}

/**
 * @brief One step up (n steps); clamped to the drive range, where the
 *        continuous move stops.
 */
void AnalogControlWidget::incrementSliderValue(int n)
{
    double lower, upper;
    driveRange(lower, upper);
    double target = sl->getValue() + n * stepSize;
    if(upper > lower && target > upper)
        target = upper;
    sl->setValue(target);

    sl->writeNow();// This will write the slider value to server

    if(upper > lower && sl->getValue() >= upper)
        contControl->clickButton(ContinousButtonsGroupBox::BUTTON_CONT_STOP );
}

/**
 * @brief One step down; clamped to the drive range, where the continuous move
 *        stops.
 */
void AnalogControlWidget::decrementSliderValue()
{
    double lower, upper;
    driveRange(lower, upper);
    double target = sl->getValue() - stepSize;
    if(upper > lower && target < lower)
        target = lower;
    sl->setValue(target);

    sl->writeNow();// This will write the slider value to server

    if(upper > lower && sl->getValue() <= lower)
        contControl->clickButton(ContinousButtonsGroupBox::BUTTON_CONT_STOP );
}



/**
 * @brief Move the slider by `changeAmount` in direction `type`, within the
 *        limits.
 */
void AnalogControlWidget::changeSliderValue(int type,double changeAmount)
{
    double lower, upper;
    driveRange(lower, upper);
    double target = type == INCREMENT ? sl->getValue() + changeAmount
                                      : sl->getValue() - changeAmount;
    if(upper > lower)
        target = target > upper ? upper : (target < lower ? lower : target);
    sl->setValue(target);

    sl->writeNow();// This will write the slider value to server

    if(upper > lower && (sl->getValue() <= lower || sl->getValue() >= upper))
    {
        contControl->clickButton(ContinousButtonsGroupBox::BUTTON_CONT_STOP );

    }

}






/** @brief Set the control (setpoint) PV. */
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

/** @brief Set the readback PV. */
void AnalogControlWidget::setAnalogOutReadbackSignalPvName(const QString & rbPvnm)
{
    readbackPropertyName=rbPvnm;
    sl->setReadbackNameProperty(readbackPropertyName);
    pvmFactory=PvMonitorFactory::getInstance();
    pvm=pvmFactory->getPvMonitor(readbackPropertyName);
}

/** @brief Set the process PV shown under the slider. */
void AnalogControlWidget::setAnalogOutProcessPvName(const QString & prPvnm)
{
    processPropertyName=prPvnm;
    apvw->setProcessParameterPV( processPropertyName);


}

/** @brief Set the process name shown. */
void AnalogControlWidget::setAnalogOutProcessName(const QString & prNm)
{
    processName=prNm;
    apvw->setProcessParameterName(processName);
}


/** @brief Set the step size. */
void AnalogControlWidget::setStepSize(double stSize)
{
   // It is being set from the parent Widget void AnalogControlWindow::createStackedWidget()

    stepSize=stSize;
    baseStepSize=stSize;
}

/** @brief Set the major tick interval. */
void AnalogControlWidget::setMajorInterval(double majIntSize)
{
  majorIntervalSize=majIntSize;


}
/** @brief Set the minor tick interval. */
void AnalogControlWidget::setMinorInterval(double minIntSize)
{
  minorintervalSize=minIntSize;


}


/** @brief Enable or disable the controls. */
void AnalogControlWidget::setEnabled(bool state)
{
    contControl->setEnabled(state);
    pc->setEnabled(state);
}

/**
 * @brief The repeat interval comes from the rate selector (kept for the
 *        signal).
 */
void AnalogControlWidget::setTimeInterval(int )
{
    /// This slot sets the time interval for the continous control  timer. This is connected with the RateSelector's ratechange(int) signal



}




/** @brief Alt+key starts continuous moves. */
void AnalogControlWidget::acceptKeyPressEvent(QKeyEvent *keyEvent )
{


        if( keyEvent->modifiers()==Qt::ALT ) //keyEvent->key()==Qt::Key_T &&
        {
            //qDebug()<<"Hello";
            incrementSliderValue();
        }

}

/** @brief Releasing the key stops them. */
void AnalogControlWidget::acceptKeyReleaseEvent(QKeyEvent *keyEvent )
{
//qDebug()<<"Stop Hello"<<keyEvent->text();
        if( keyEvent->key()==Qt::ALT ) //keyEvent->key()==Qt::Key_T &&
        {

            contControl->stopPbclicked();
        }

}
