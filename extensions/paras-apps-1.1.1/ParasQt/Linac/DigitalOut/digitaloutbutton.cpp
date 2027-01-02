// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file digitaloutbutton.cpp
 * @brief DigitalOutButton implementation.
 *
 * A click before the PV has delivered a value writes nothing.
 */
#include "digitaloutbutton.h"
#include <QKeyEvent>   // came in through the QE headers before the port
#include<QDebug>
#include<QHBoxLayout>
#include<QSettings>
#include<ParasPVManager.h>

#include <linacpaths.h>


/*DigitalOutButton::DigitalOutButton(QWidget *parent) : QWidget(parent)
{

}*/

DigitalOutButton::DigitalOutButton(QString pvname,QString id,QWidget *parent) : QWidget(parent)
{

    pvm=0;
    setId(id);
    setupGui();
    installEventFilter(this);
    dlog=new DoutButtonDialog(this);
    dlog->setWindowTitle(idKey);
    connect(dlog,SIGNAL(accepted()),this,SLOT(okAction()));
    setVariableNameProperty(pvname);   /// after dlog: it sets the dialog's button type
}



DigitalOutButton::DigitalOutButton(QString id,QWidget *parent) : QWidget(parent)
{
    pvm=0;
    setId(id);
    setupGui();
    installEventFilter(this);
    dlog=new DoutButtonDialog(this);
    dlog->setWindowTitle(idKey);
    connect(dlog,SIGNAL(accepted()),this,SLOT(okAction()));

    //setupControl();
}

/** @brief Set the id. */
void DigitalOutButton::setId(QString id)
{
    idKey=id;
    setObjectName(idKey);
}


/** @brief Build the button and colours. */
void DigitalOutButton::setupGui()
{
    /// Creating default text color string for zero and one state
    zeroStateColorString=QString("gray");
    oneStateColorString=QString("red");

    /// Creating two pallates for two states and Assigning default text color
    zPalette=new QPalette();
    oPalette=new QPalette();
    zPalette->setColor(QPalette::Foreground,QColor(zeroStateColorString));
    oPalette->setColor(QPalette::Foreground,QColor(oneStateColorString));

    falseText= QString("Off");
    trueText= QString("On");

    /// Creating new Radio Button.
    rb=new QRadioButton(falseText,this);
    /// Default Style Sheet. Can be made reading from the Settings File.
    DEFAULT_STYLE_SHEET = QString("::indicator::checked {image: url(:/IMAGES/Dark Red.png);}::indicator::unchecked {image: url(:/IMAGES/Gray.png);}");
    DEFAULT_STYLE_SHEET_REVERSE=QString("::indicator::checked {image: url(:/IMAGES/Gray.png);}::indicator::unchecked {image: url(:/IMAGES/Dark Red.png);}");


    rb->setStyleSheet(DEFAULT_STYLE_SHEET);

    rb->setFont(QFont(QString("Arial"), 12, QFont::Bold));


   // connect(rb,SIGNAL(clicked()),this,SLOT(onRadioButtonClick()));
    connect(rb,SIGNAL(clicked(bool)),this,SLOT(onRadioButtonClick(bool)));



    dispType=qgetenv("DISPLAY_TYPE");
    if(dispType.toUpper()=="VIEW") rb->setEnabled(false);


    QHBoxLayout *hbox=new QHBoxLayout;


    hbox->setContentsMargins(0,0,0,0);/// This is done to overcome the problem of Widget getting cut in the table cell.

    hbox->addWidget(rb);

    setLayout(hbox);


}

/** @brief Use PV `pv` for writing. */
void DigitalOutButton::setupControl(QString pv)
{
    /// Was: a QEString used for writing. The PARAS client writes directly;
    /// registering the PV here connects it before the first click.
    ParasPVManager::shared()->registerPV(pv);
}


/** @brief Set the font. */
void DigitalOutButton::setFont(const QFont & f)
{
     rb->setFont(f);
}

/** @brief Read the settings (INI_FILE_PATH). */
void DigitalOutButton::loadSettings()
{

    QByteArray value = qgetenv("INI_FILE_PATH");
    QString iniFilePath=value.constData();
    //QSettings settings(QString("%1/%2").arg(iniFilePath).arg(QString("Settings.ini")), QSettings::IniFormat);


}

/** @brief A new value: show its text. */
void DigitalOutButton::updateText(const QString& data,QString pvn)
{
   /// This is slot , which is called when the dataAvailable
   /// Signal is fired form the pvmonitor object.( It is created
   /// in DigitalOut::setVariableNameProperty)

   if(pvName==pvn)
   {
     rb->setText(data);
   }

//qDebug()<<data;



  updatePalette();







  emit stateChanged(rb->isChecked());
}

/** @brief Update the colours. */
void DigitalOutButton::updateState(const QString& /*data*/)
{

   // qDebug()<<"********************"<<data;


}


/** @brief Write 1 when checked, 0 when not. */
void DigitalOutButton::onRadioButtonClick(bool state)
{
    /// Radio button clicked: write 1 when it became checked, else 0 (as the
    /// QEString write did). Nothing before the PV has delivered a value.
    if(!pvm || !pvm->isConnected() || pvm->getCurrentState().isEmpty())
    {
        return;
    }
    ParasPVManager::shared()->writePV(pvName, state ? 1 : 0);
}



/** @brief Hide or show the widget. */
void DigitalOutButton::hideWidget(bool state)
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



/** @brief Use PV `vnp_str`. */
void DigitalOutButton::setVariableNameProperty(QString  vnp_str)
{
    /// This is a Public Method. This receives the Pv Name
    /// which will be controlled by this radio button.

    pvName=vnp_str; /// Keeping the pv name stored locally.

    readButtonType();
    setButtonType(btnType);


    if(btnType==BUTTON_TYPE_REVERSE)
    {
         dlog->setButtonType(BUTTON_TYPE_REVERSE);

    }
    else
    {
          dlog->setButtonType(BUTTON_TYPE_NORMAL);
    }


    /// Assigning the Pv Name to hidden Epics Qt Check Box.
    //cb->setVariableNameProperty(pvName);
    setupControl(pvName);

    /// Creating a monitor for this Pv
    pvm=new PvMonitor(vnp_str,this);
    connect(pvm,SIGNAL(dataAvailable(QString,QString)),this,SLOT(updateText(QString,QString)));


    if(dispType.toUpper()=="VIEW")
    {
         rb->setToolTip(rb->toolTip()% QString("\n View Mode"));
    }




}


/** @brief Read the button type (normal or reverse) from the configuration. */
void DigitalOutButton::readButtonType()
{


    /// Setting default button type as Normal
    btnType=BUTTON_TYPE_NORMAL;



    /// Reading types of the button.
    QSettings settings(QString("%1/%2").arg(getIniFilePath()).arg(QString("DoutButtonTypes.ini")), QSettings::IniFormat);

    btnType=settings.value(QString("%1_BUTTON_TYPE").arg(pvName)).toInt();


    //zeroStateColorString=settings.value(QString("%1_BUTTON_Low_Text_Color").arg(pvName)).toString();
    //oneStateColorString=settings.value(QString("%1_BUTTON_High_Text_Color").arg(pvName)).toString();

    //updatePalette();

}


/** @brief Set the button type. */
void DigitalOutButton::setButtonType(int type)
{
    if(type==BUTTON_TYPE_NORMAL || type==BUTTON_TYPE_REVERSE)
    {
        btnType=type;

        if(btnType==BUTTON_TYPE_REVERSE)
        {

             rb->setStyleSheet(DEFAULT_STYLE_SHEET_REVERSE);
             rb->setToolTip( pvName % QString("\n Reverse Button (1=Low , 0=High)\nID=%1").arg(idKey));
        }
        else
        {
            rb->setToolTip( pvName % QString("\n Normal Button (1=High , 0=Low)\nID=%1").arg(idKey));
        }

    }
    else
    {
        qDebug()<<"DigitalOutButton::setButtonType(int type)==>Invalid Button type supplied.Ignoring";
    }

}


/** @brief Key handling for the button. */
bool DigitalOutButton::eventFilter(QObject *, QEvent *event) // QObject * obj
{
    if(event->type() == QEvent::KeyPress )
       {

       QKeyEvent *keyEvent = static_cast<QKeyEvent*>(event);

    if(keyEvent->type() == QEvent::KeyPress )
       {
         if(keyEvent->key()==Qt::Key_F3)
         {

             //qDebug()<<QString("Hello ffrom %1").arg(idKey);
             if(!dlog->isVisible())   dlog->show();
             event->accept();
             return true;
         }
       }

       }

    return false;


}

 /** @brief The O key. */
 void DigitalOutButton::okAction()
 {
     qDebug()<<"O Pressed";
     zeroStateColorString=dlog->getLowTextColor();
     zPalette->setColor(QPalette::Foreground,QColor(zeroStateColorString));

     oneStateColorString=dlog->getHighTextColor();
     oPalette->setColor(QPalette::Foreground,QColor(oneStateColorString));

     updatePalette();



 }

 /** @brief Colour by state. */
 void DigitalOutButton::updatePalette()
 {
     if(!pvm) return;
     if(pvm->getIntegerValue()==0)
     {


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
