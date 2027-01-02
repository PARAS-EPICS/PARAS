// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file digitalout.cpp
 * @brief DigitalOut implementation.
 *
 * Nothing is written until the PV is connected and has delivered a value
 * (canWrite), so a fresh panel never switches a device; a disconnect cancels a
 * press-release cycle.
 */
#include "digitalout.h"
#include<QDebug>
#include<QHBoxLayout>
#include<QSettings>
#include<DigitalOut/doutbuttondetails.h>
#include<ParasPVManager.h>
DigitalOut::DigitalOut(QString id, QWidget *parent) : QWidget(parent),idKey(id)
{
   // idKey=id;

    //if(!isConfigread) readConfigFile();


    setObjectName(idKey);

    // The hidden QECheckBox is gone: clicks write through the PARAS client.
    pvm=0;
    pressValue=-1;
    btnType=BUTTON_TYPE_NORMAL;
    btnFunctionalType=FUNCTIONAL_TYPE_ON_OFF;

    createPalette();

    createRadioButton();





    dispType=qgetenv("DISPLAY_TYPE");
    if(dispType.toUpper()=="VIEW") rb->setEnabled(false);


    QHBoxLayout *hbox=new QHBoxLayout;


    hbox->setContentsMargins(0,0,0,0);/// This is done to overcome the problem of Widget getting cut in the table cell.

    hbox->addWidget(rb);

    setLayout(hbox);


}

void DigitalOut::setFont(const QFont & f)
{
    /// This is a public slot. Can be set from outside.
    rb->setFont(f);
}

void DigitalOut::loadSettings()
{

    QByteArray value = qgetenv("INI_FILE_PATH");
    QString iniFilePath=value.constData();
    //QSettings settings(QString("%1/%2").arg(iniFilePath).arg(QString("Settings.ini")), QSettings::IniFormat);


}

void DigitalOut::updateText(const QString& data,QString pvn)
{
   /// This is slot , which is called when the dataAvailable
   /// Signal is fired form the pvmonitor object.( It is created
   /// in DigitalOut::setVariableNameProperty)

   if(pvName==pvn)
   {
     rb->setText(data);
   }

   updatePellete();



  emit stateChanged(rb->isChecked());
}

void DigitalOut::updateState(const QString& /*data*/)
{

   // qDebug()<<"********************"<<data;


}


void DigitalOut::onRadioButtonClick()
{
    /// This is slot connected with the Radio button Click.
    /// On-off button: write the opposite of the PV's present state (what the
    /// hidden QECheckBox did). Normal and reverse buttons both write.
    if(btnFunctionalType==FUNCTIONAL_TYPE_PRESS_RELEASE)
    {
        return;   /// press-release buttons write on press and release instead
    }
    if(canWrite())
    {
        writeValue(pvm->getIntegerValue()==0 ? 1 : 0);
    }
}

void DigitalOut::onRadioButtonPressed()
{
    /// Press-release button, press: write the opposite of the present state.
    if(canWrite())
    {
        pressValue = pvm->getIntegerValue()==0 ? 1 : 0;
        writeValue(pressValue);
    }
}

void DigitalOut::onRadioButtonReleased()
{
    /// Press-release button, release: write back the value from before the
    /// press (taken from the press, not from a monitor that may lag).
    if(pressValue>=0 && pvm && pvm->isConnected())
    {
        writeValue(pressValue==0 ? 1 : 0);
    }
    pressValue=-1;
}

bool DigitalOut::canWrite() const
{
    return pvm && pvm->isConnected() && !pvm->getCurrentState().isEmpty() && rb->isEnabled();
}

void DigitalOut::writeValue(int value)
{
    ParasPVManager::shared()->writePV(pvName, value);
}

void DigitalOut::onConnectionChanged(const QString &, bool state)
{
    /// Disconnected: show it, as QE widgets did, and stop a press-release cycle.
    if(!state)
    {
        pressValue=-1;
        rb->setToolTip(pvName % QString("\n DISCONNECTED"));
    }
}

void DigitalOut::hideWidget(bool state)
{
   if(state)
   {
     rb->hide();
   }
   else
   {
     rb->show();
   }
}



void DigitalOut::setVariableNameProperty(QString  vnp_str)
{
    /// This is a Public Method. This receives the Pv Name
    /// which will be controlled by this radio button.

    pvName=vnp_str; /// Keeping the pv name stored locally.

    getButtonDetails(pvName);


  //  QByteArray value = qgetenv("INI_FILE_PATH");
  //  QString iniFilePath=value.constData();


    /// Reading types of the button.
  //  QSettings settings(QString("%1/%2").arg(iniFilePath).arg(QString("DoutButtonTypes.ini")), QSettings::IniFormat);

  //  btnType=settings.value(QString("%1_BUTTON_TYPE").arg(pvName)).toInt();

   if(btnFunctionalType==FUNCTIONAL_TYPE_PRESS_RELEASE)
   {
      QString  DEFAULT_STYLE_SHEET_PRESS_REL=QString("::indicator::pressed {image: url(:/IMAGES/Green.png);}::indicator::released {image: url(:/IMAGES/Orange.png);}");
      rb->setStyleSheet(DEFAULT_STYLE_SHEET_PRESS_REL);
      connect(rb,SIGNAL(pressed()),this,SLOT(onRadioButtonPressed()));
      connect(rb,SIGNAL(released()),this,SLOT(onRadioButtonReleased()));
   }
   else
   {


    if(btnType==BUTTON_TYPE_REVERSE)
    {
         rb->setStyleSheet(DEFAULT_STYLE_SHEET_REVERSE);
         rb->setToolTip( pvName % QString("\n Reverse Button (1=Low , 0=High)"));
         connect(rb,SIGNAL(clicked()),this,SLOT(onRadioButtonClick()));
    }
    else
    {
        rb->setToolTip( pvName % QString("\n Normal Button (1=High , 0=Low)\nID=%1").arg(idKey));
        /// Normal buttons write too (the QE version had this connection
        /// commented out, so they only showed the state).
        connect(rb,SIGNAL(clicked()),this,SLOT(onRadioButtonClick()));
    }

   }

    /// Creating a monitor for this Pv
    pvm=new PvMonitor(vnp_str,this);
    connect(pvm,SIGNAL(dataAvailable(QString,QString)),this,SLOT(updateText(QString,QString)));
    connect(pvm,SIGNAL(connectionChanged(QString,bool)),this,SLOT(onConnectionChanged(QString,bool)));


    if(dispType.toUpper()=="VIEW")
    {
         rb->setToolTip(rb->toolTip()% QString("\n View Mode"));
    }




}

void DigitalOut::updatePellete()
{
    if(pvm->getIntegerValue()==0)
    {
      rb->setChecked(false);

      if(btnType==BUTTON_TYPE_NORMAL)
      {
        rb->setPalette(*zPalette);
      }
      else
      {
        rb->setPalette(*oPalette);
      }



    }
    else
    {
        rb->setChecked(true);
        if(btnType==BUTTON_TYPE_NORMAL)
        {
          rb->setPalette(*oPalette);
        }
        else
        {
          rb->setPalette(*zPalette);
        }
    }
}




void DigitalOut::createPalette()
{
    /// Creating default text color string for zero and one state
    zeroStateColorString=QString("black");
    oneStateColorString=QString("black");

    /// Creating two pallates for two states and Assigning default text color
    zPalette=new QPalette();
    oPalette=new QPalette();
    zPalette->setColor(QPalette::Foreground,QColor(zeroStateColorString));
    oPalette->setColor(QPalette::Foreground,QColor(oneStateColorString));

    falseText= QString("Off");
    trueText= QString("On");

}





void DigitalOut::createRadioButton()
{
    /// Creating new Radio Button.
    rb=new QRadioButton(falseText,this);
    /// Default Style Sheet. Can be made reading from the Settings File.
    DEFAULT_STYLE_SHEET = QString("::indicator::checked {image: url(:/IMAGES/Dark Red.png);}::indicator::unchecked {image: url(:/IMAGES/Gray.png);}");
    DEFAULT_STYLE_SHEET_REVERSE=QString("::indicator::checked {image: url(:/IMAGES/Gray.png);}::indicator::unchecked {image: url(:/IMAGES/Dark Red.png);}");


    DEFAULT_FONT=QFont(QString("Arial"), 12, QFont::Bold);


    rb->setStyleSheet(DEFAULT_STYLE_SHEET);

    rb->setFont(DEFAULT_FONT);


    //connect(rb,SIGNAL(clicked()),this,SLOT(onRadioButtonClick()));
}


void DigitalOut::getButtonDetails(QString pvnm)
{
    DoutButtonDetails *b_deails= DoutButtonDetails::getInstance();
    if(!pvnm.isEmpty())
    {
        btnType=b_deails->getDoutButtonParameter(pvnm,DoutButtonDetails::BUTTON_TYPE_LOCATION).toInt();
        btnFunctionalType=b_deails->getDoutButtonParameter(pvnm,DoutButtonDetails::FUNCTIONAL_TYPE_LOCATION).toInt();
    }
    else
    {
        btnType=BUTTON_TYPE_NORMAL;
    }
}
