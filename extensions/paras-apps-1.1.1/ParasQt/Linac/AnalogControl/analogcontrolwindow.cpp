// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file analogcontrolwindow.cpp
 * @brief AnalogControlWindow implementation.
 *
 * For the chosen parameter it keeps its name, process PV (readback), signal PV
 * (setpoint), step and intervals, and hands them to the AnalogControlWidget.
 */
#include "analogcontrolwindow.h"
#include<QVBoxLayout>
#include<QDebug>
#include<QPainter>
#include <QPaintEvent>
#include <QPen>
/**
 * @brief Window `id` with one control per parameter of `nmList` (with their PV
 *        keys, steps and intervals).
 */
AnalogControlWindow::AnalogControlWindow(int id, const QStringList & nmList,
                                         const QStringList & procPvKeyList,
                                         const QStringList & sigPvKeyList,
                                         const QList<double> & stepSizeList,
                                         const QList<double> & majorIntervalList,
                                         const QList<double> & minorintervalList,
                                         QWidget *parent) :
    QWidget(parent),
    selfId(id)
{

    setObjectName(QString("ACWINDOW-%1").arg(selfId));
    installEventFilter(this);




      /// Initialization

            defaultBorderPenColorString=QString("red");

      /// End of Initialization


      /// Assigingment. Assigns the parameters received as argument.

            /* nameList
             * It is the name of the parameter.Selectionbar requires it.
             */

            nameList=nmList;

             /* processPvKeyList
              * This is the EPICS Pv name for process parameter.
              * This is required to display the process Pv values and required by AnalogControlWidget.
              */

             processPvKeyList=procPvKeyList;

             /* signalPvKeyList
              * This is the EPICS Pv name for process parameter.
              * This is required to control analog parameter and required by AnalogControlWidget.
              */

             signalPvKeyList=sigPvKeyList;

             stepSizelist=stepSizeList;
             majorIntervallist=majorIntervalList;
             minorintervallist=minorintervalList;


       /// end of Assigingment.


     bar=new  SelectionBar(selfId,nameList,this);

     connect(bar,SIGNAL(pvChosen(int,QString)),this,SLOT(onSelectionChange(int,QString)));
     connect(bar,SIGNAL(releaseClicked()),this,SLOT(onReleaseClick()));


     createStackedWidget();
     stackedWidget->setCurrentIndex(lastIndex);



    /// Creating lay out

    QVBoxLayout *vBox=new QVBoxLayout;
    vBox->addWidget(bar);
    vBox->addWidget(stackedWidget);



    setLayout(vBox);

}

/** @brief One control per parameter in a stacked widget. */
void AnalogControlWindow::createStackedWidget()
{
   stackedWidget=new QStackedWidget(this);

   for(int i=0;i<nameList.size();++i)
   {
       AnalogControlWidget * acw = new AnalogControlWidget(i,this);

       acw->setMajorInterval(majorIntervallist.at(i));
       acw->setMinorInterval(minorintervallist.at(i));


       acw->setAnalogOutControlSignalPvName(signalPvKeyList.at(i));
       acw->setAnalogOutReadbackSignalPvName(signalPvKeyList.at(i));
       acw->setAnalogOutProcessPvName(processPvKeyList.at(i));
       acw->setAnalogOutProcessName(nameList.at(i));
       acw->setStepSize(stepSizelist.at(i));


       connect(acw,SIGNAL(processValueChanged()),this,SLOT(setProcessValue()));
       //connect(this,SIGNAL(keyPress(QKeyEvent*)),acw,SLOT(acceptKeyPressEvent(QKeyEvent*)));
       //connect(this,SIGNAL(keyRelease(QKeyEvent*)),acw,SLOT(acceptKeyReleaseEvent(QKeyEvent*)));

       connect(this,SIGNAL(scanCode(int)),acw,SIGNAL(scanCode(int)));
       connect(this,SIGNAL(upKeyPress()),acw,SLOT(incrementSliderValue()));
       connect(this,SIGNAL(downKeyPress()),acw,SLOT(decrementSliderValue()));


       stackedWidget->addWidget(acw);

   }
   AnalogControlWidget * acw1 = new AnalogControlWidget(-1,this);
   acw1->setEnabled(false);
   stackedWidget->addWidget(acw1);
   lastIndex=nameList.size();

}

/** @brief Show the control of the selected parameter. */
void AnalogControlWindow::onSelectionChange(int ,QString parameter)
{
    //qDebug()<<QString(" Index %1 Name %2").arg(index).arg(parameter);


    /// This is to ensure that if a slider is in continous control , that gets stop before the selection
    /// change take place.
    dynamic_cast<AnalogControlWidget * > (stackedWidget->currentWidget())->clickStopButton();

    if(nameList.contains(parameter))
    {
       stackedWidget->setCurrentIndex(nameList.indexOf(parameter));

       stackedWidget->widget(nameList.indexOf(parameter))->setEnabled(true);
       setProcessValue();

    }
}

/** @brief Show the last control again. */
void AnalogControlWindow::onReleaseClick()
{
    stackedWidget->setCurrentIndex(lastIndex);
    stackedWidget->widget(lastIndex)->setEnabled(false);

}


/** @brief Pass the process value to the selection bar. */
void AnalogControlWindow::setProcessValue()
{
    /// This is a slot. Via this slot process value is transfered to Bar for display.
    bar->setProcessValue(
          dynamic_cast<AnalogControlWidget * >
                (stackedWidget->currentWidget())->getProcessValue()
                        );

}



/** @brief Set the key code that moves up. */
void AnalogControlWindow::setUpKeyCode(int num)
{
   upkeyCode=num;
}

/** @brief Set the key code that moves down. */
void AnalogControlWindow::setDownKeyCode(int num)
{
   downkeyCode=num;
}



/** @brief Draw the boundary rectangle. */
void AnalogControlWindow::paintEvent(QPaintEvent *) //aPaintEvent
{
/// This draws the boundary rectangle



        QPainter painter(this);

        painter.setRenderHint(QPainter::Antialiasing);

        QPen pen=QPen(defaultBorderPenColorString);// Read it from configuration file.

        painter.setPen(pen);

        painter.drawRect(0,0,width(),height());
}

/** @brief No key handling here (kept for the event filter interface). */
bool AnalogControlWindow::eventFilter(QObject *, QEvent *event) // QObject * obj
{


   /* if( event->type() == QEvent::KeyRelease)//event->type() == QEvent::KeyPress ||
    {
         QKeyEvent *keyEvent = static_cast<QKeyEvent*>(event);
         qDebug()<< keyEvent->nativeScanCode()<<" Self Id="<<selfId<<"Upkey Code="<<upkeyCode;

         if(keyEvent->nativeScanCode()==upkeyCode)
         {

               emit upKeyPress();
         }
         else if(keyEvent->nativeScanCode()==downkeyCode)
         {
              emit downKeyPress();
         }


      return true;




    }*/

    return false;
  }


