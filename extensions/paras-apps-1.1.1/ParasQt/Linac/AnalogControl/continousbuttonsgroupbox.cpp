// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file continousbuttonsgroupbox.cpp
 * @brief ContinousButtonsGroupBox implementation (rates in
 *        analogcontrolconstants.h).
 */
#include"continousbuttonsgroupbox.h"
#include<QHBoxLayout>
#include<QPushButton>
#include<QTimer>
#include<QDebug>
#include<AnalogControl/analogcontrolconstants.h>
/** @brief #include\<lookfeelsettings.h> */
ContinousButtonsGroupBox::ContinousButtonsGroupBox(QWidget *parent) :
    QWidget(parent)
{

   /* Continous button group box is used to set up continous up or down in analog
    * control.
    */

            /// Initializing
            /// can be made to read from a config file
            activeStateFontColor=QString("color: red;");
            passiveStateFontColor=QString("color: black;");

            slowRateTimeInterval=AnalogControlConstants::SLOW_RATE_TIME_INTERVAL;
            mediumRateTimeInterval=AnalogControlConstants::MEDIUM_RATE_TIME_INTERVAL;
            fastRateTimeInterval=AnalogControlConstants::FAST_RATE_TIME_INTERVAL;


                    // LookFeelSettings *lfs= LookFeelSettings::getInstance();
                    presentMode=MODE_STOP;
                    timeoutTime=100;// milli sec correspond to Slow
                    int rateBoxFontSize =11;
                    int rateBoxHeight =20;
                    int fixedWidthVal=30;

           /// End of Initializing



    continuousUpPb=new QPushButton(">>",this);
    continuousUpPb->setFixedWidth(fixedWidthVal);
    continuousUpPb->setFixedHeight(rateBoxHeight);
    continuousUpPb->setToolTip(QString("Click to start cont. increase"));
    connect(continuousUpPb,SIGNAL(clicked()),this,SLOT(continuousUpPbclicked()));




    continousDownPb=new QPushButton("<<",this);
    continousDownPb->setFixedWidth(fixedWidthVal);
    continousDownPb->setFixedHeight(rateBoxHeight);
    continousDownPb->setToolTip(QString("Click to start cont. decrease"));
    connect(continousDownPb,SIGNAL(clicked()),this,SLOT(continuousDownPbclicked()));


    stopPb=new QPushButton("||",this);
    stopPb->setFixedWidth(fixedWidthVal);
    stopPb->setFixedHeight(rateBoxHeight);
    stopPb->setToolTip(QString("Click to stop cont. change"));
    connect(stopPb,SIGNAL(clicked()),this,SLOT(stopPbclicked()));


    QHBoxLayout *buttonHBox=new QHBoxLayout;
    buttonHBox->addWidget(continousDownPb);
    buttonHBox->addWidget(stopPb);
    buttonHBox->addWidget(continuousUpPb);


    //setFlat(true);
    setLayout(buttonHBox);
   // buttonGroupBox->setFixedWidth(130);
  // setFixedHeight(qMax(rateBoxHeight,lfs->getContinousButtonsGroupboxHeight()));//60 rateBoxHeight
   setFont(QFont("Times", rateBoxFontSize, QFont::Bold));




    timer=new QTimer(this);
    connect(timer,SIGNAL(timeout()),this,SLOT(onTimerTimeout()));

}

/** @brief Press button `buttonType` (up, stop or down). */
void ContinousButtonsGroupBox::clickButton(int buttonType)
{


    switch(buttonType)
    {
        case BUTTON_CONT_DOWN:
          continousDownPb->click();
        break;

        case BUTTON_CONT_STOP:
          stopPb->click();

        break;

        case  BUTTON_CONT_UP:
        continuousUpPb->click();
        break;
    }
}

/** @brief Enable the up button. */
void ContinousButtonsGroupBox::setEnabledUpButton(bool condition)
{
    continuousUpPb->setEnabled(condition);
}

/** @brief Enable the down button. */
void ContinousButtonsGroupBox::setEnabledDownButton(bool condition)
{
    continousDownPb->setEnabled(condition);
}


/** @brief Use the repeat interval of rate `mode`. */
void ContinousButtonsGroupBox::receiveTimeIntervalMode(int mode)
{
    if(mode==AnalogControlConstants::RATE_SLOW)
    {
         //qDebug()<<"Slow Rate";
         setTimeInterval(slowRateTimeInterval);
    }
    else if(mode==AnalogControlConstants::RATE_MEDIUM)
    {
      //qDebug()<<"Medium Rate";
      setTimeInterval(mediumRateTimeInterval);
    }
    else
    {
        //qDebug()<<"Fast Rate";
        setTimeInterval(fastRateTimeInterval);
    }


}


/** @brief Set the repeat interval in ms (non-negative). */
void ContinousButtonsGroupBox::setTimeInterval(int interval)
{

    if(interval>=0)
    {
            timeoutTime=interval;
            if(timer->isActive())
            {
                timer->stop();
                timer->start(timeoutTime);
            }
    }
    else
    {
        //emit errorMessage(QString("ContinousButtonsGroupBox::setTimeInterval==> Received negetive time interval , ignoring and using last valid value"));
        emit logMessage(QString("ContinousButtonsGroupBox::setTimeInterval==> Received negetive time interval , ignoring and using last valid value"));
    }


}

/** @brief Signal one step in the present mode. */
void ContinousButtonsGroupBox::onTimerTimeout()
{
   emit timeOut(presentMode);

    if(presentMode==MODE_UP) {
        emit timeOutUp();
    }
    else if(presentMode==MODE_DOWN){
       emit timeOutDown();
    }

}



/** @brief Start moving up. */
void ContinousButtonsGroupBox::continuousUpPbclicked()
{
    /// this private slot is called when continuousUpPb button is clicked.
   presentMode=MODE_UP;
   changeState();
   timer->start(timeoutTime);

}

/** @brief Start moving down. */
void ContinousButtonsGroupBox::continuousDownPbclicked()
{
    /// this private slot is called when continuousDownPb button is clicked.
    /// Its responsibility is to change the presentMode to MODE_DOWN, calling the
    /// function to change the state  and starting the timer.

   presentMode=MODE_DOWN;
   changeState();
   timer->start(timeoutTime);
}

/** @brief Stop. */
void ContinousButtonsGroupBox::stopPbclicked()
{
    /// this private slot is called when stopPb button is clicked.

    presentMode=MODE_STOP;
    changeState();
    if(timer->isActive()) timer->stop();
    emit stopped();

}

/** @brief Start or stop the timer for the present mode. */
void ContinousButtonsGroupBox::changeState()
{
    switch(presentMode)
    {
      case MODE_DOWN:
            continuousUpPb->setEnabled(false);
            continousDownPb->setEnabled(false);
            changeLook(continousDownPb,true);
        break;

       case MODE_STOP:
            continuousUpPb->setEnabled(true);
            changeLook(continuousUpPb,false);
            continousDownPb->setEnabled(true);
            changeLook(continousDownPb,false);
        break;

      case MODE_UP:
            continuousUpPb->setEnabled(false);
            continousDownPb->setEnabled(false);
            changeLook(continuousUpPb,true);
        break;
    }
}

/** @brief Show `pb` as active or not. */
void ContinousButtonsGroupBox::changeLook(QPushButton *pb,bool state)
{
    /* Change look is a private function which change the look of the active button.
     * If button is "Active " or "Enabled" its font color is changed to red and font size is
     * increased from 0 point to 12 point.
     *  ACTIVE_STATE_FONT_SIZE=12;
     *  PASSIVE_STATE_FONT_SIZE=10;
     */



    if(state)
    {//Active state
        pb->setFont(QFont("Arial",ACTIVE_STATE_FONT_SIZE,QFont::Bold));
        pb->setStyleSheet(activeStateFontColor);
    }
    else
    { // passive state
        pb->setFont(QFont("Arial",PASSIVE_STATE_FONT_SIZE,QFont::Normal));
        pb->setStyleSheet(passiveStateFontColor);
    }
}

/** @brief True while moving. */
bool ContinousButtonsGroupBox::isTimerRunning() const
{
    /* This is a public function which inform that timer is running or not.
     *
     */
    return timer->isActive();
}


/** @brief Set the repeat interval of rate `mode`. */
void ContinousButtonsGroupBox::setTimeIntervalValues(int mode,int value)
{

    /* This is a public method.
     * Parent class Analog control widget can read slow , medium and fast rate values
     * from the config file and set them by calling this function.Default value is
     * Hard coded values in AnalogControlConstants which is set at the constructor
     *
     */

    if(mode==AnalogControlConstants::RATE_SLOW)
    {
         slowRateTimeInterval=value;
    }
    else if(mode==AnalogControlConstants::RATE_MEDIUM)
    {
          mediumRateTimeInterval=value;
    }
    else
    {
         fastRateTimeInterval=value;
    }
}
