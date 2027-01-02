// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file analogcontrolpanel.cpp
 * @brief AnalogControlPanel implementation: parses the CSV (comma separated,
 *        comment lines skipped) and builds the windows.
 */
#include "analogcontrolpanel.h"
#include<ConfigFileProcessing/configfileprocessing.h>
#include<QDebug>
#include<QSettings>
#include<AnalogControl/analogcontrolconstants.h>
#include <QVBoxLayout>
/** @brief The panel; INI_FILE_PATH gives the configuration directory. */
AnalogControlPanel::AnalogControlPanel(QWidget *parent) : QWidget(parent)
{


    QByteArray value = qgetenv("INI_FILE_PATH");
    iniFilePath=value.constData();
readSettings();
readDatabase();
printLists();
createGUI();
}


/** @brief Read Settings.ini. */
void AnalogControlPanel::readSettings()
{
    QString fileName=QString("%1/Settings.ini").arg(iniFilePath);
    QSettings settings(fileName, QSettings::IniFormat);
    numberOfSliders=settings.value(QString("NUMBER_OF_SLIDERS")).toInt();
    numOfSliderRows=settings.value(QString("NUMBER_OF_SLIDER_ROWS")).toInt();


    for(int i=0;i<numberOfSliders ;++i)
    {

        if(settings.value(QString("ACWINDOW_%1_UP_KEY_SCAN_CODE").arg(i)).toInt()==0)
        {
            upKeyScanCodesList<<(-1);
        }
        else
        {
           upKeyScanCodesList<<settings.value(QString("ACWINDOW_%1_UP_KEY_SCAN_CODE").arg(i)).toInt();
        }

        if(settings.value(QString("ACWINDOW_%1_DOWN_KEY_SCAN_CODE").arg(i)).toInt()==0)
        {
            downKeyScanCodesList<<(-1);
        }
        else
        {
           downKeyScanCodesList<<settings.value(QString("ACWINDOW_%1_DOWN_KEY_SCAN_CODE").arg(i)).toInt();
        }


    }



}


/**
 * @brief Read the analog output channel settings ("Ao Channel Settings.csv").
 */
void AnalogControlPanel::readDatabase()
{






    //QString fileName=QString("/home/arindam/EPICS_QT_Projects/LEBT(EPICSSQT)/LEBT_EPICSQT/Ao Channel Settings.csv");
    QString fileName=QString("%1/Ao Channel Settings.csv").arg(iniFilePath);

    //emit logMessage(QString("AnalogInInfo==> File name Obtained from global settings %1").arg(fileName));

    QString commentString=QString("#");
    QString delimiterString=QString("%");

    ConfigFileProcessing cfp;



    lineList=cfp.readFile(fileName,commentString);

    numberOfAnalogOutParameters=cfp.getParameterCount(lineList,delimiterString);

    //emit logMessage(QString("AnalogInInfo==> Number of Analog in parameters obtained from database file %1").arg(numberOfAnalogInParameters));


    positionOfParameterCount=cfp.getStartPositionOfParameters(lineList,delimiterString);

    numberOfColumns=cfp.getColumnNumber();
    if(numberOfColumns<=0)
    {
       numberOfColumns=TOTAL_FIELD_COUNT;
       qDebug()<<"AnalogControlPanel::readDatabase()==>Received invalid number of Column. Value is ="
              <<numberOfColumns;
    }

    /////////////////////// For Testing Purpose///////////////////
  // qDebug()<<"Analog In Info"<<lineList;
  // qDebug()<<"Analog In Info numberOfAnalogInParameters="<<numberOfAnalogInParameters;
  // qDebug()<<"Analog In Info positionOfParameterCount="<<positionOfParameterCount;





    for(int counter=positionOfParameterCount;counter<numberOfAnalogOutParameters + positionOfParameterCount;++counter)
    {


        QString line=lineList.at(counter);

        QStringList fields = line.split(QString(","));//line.split(",")

        aoParameterNameList<<fields.at(PARAMETER_NAME_LOCATION);
        aoParameterProcessPvKeyList<<fields.at(PROCESS_PV_KEY_LOCATION);
        aoParameterSignalPvKeyList<<fields.at(SIGNAL_PV_KEY_LOCATION);

        if(fields.at(STEP_SIZE_LOCATION).toDouble()>0.0)
        {
            stepSizeList<<fields.at(STEP_SIZE_LOCATION).toDouble();
        }
        else
        {
            stepSizeList<<1.0;
        }



            majorIntervalList<<fields.at(MAJOR_INTERVAL_LOCATION).toDouble();
            minorIntervalList<<fields.at(MINOR_INTERVAL_LOCATION).toDouble();




    }

//qDebug()<<" Step Size List"<<stepSizeList;
//qDebug()<<" MAjor Interval"<<majorIntervalList;
}

/** @brief Print the lists read (debugging). */
void AnalogControlPanel::printLists()
{
    qDebug()<<" Ao Parameter Name List"<<aoParameterNameList;
    qDebug()<<" Ao Parameter aoParameter Process PvKey List"<<aoParameterProcessPvKeyList;
    qDebug()<<" Ao Parameter aoParameter Signal PvKey List"<<aoParameterSignalPvKeyList;
    qDebug()<<" Ao Parameter StepSize List"<<stepSizeList;
}

/** @brief Build the analog control windows. */
void AnalogControlPanel::createGUI()
{

 // int numberOfSliders=6;// read it from config file

    if(numberOfSliders<=0)
    {
       numberOfSliders=AnalogControlConstants::DEFAULT_NUMBER_OF_SLIDERS;
    }

  for(int i=0;i<numberOfSliders;++i)
    {
        AnalogControlWindow * acw= new AnalogControlWindow(i,
                                                           aoParameterNameList,
                                                           aoParameterProcessPvKeyList,
                                                           aoParameterSignalPvKeyList,
                                                           stepSizeList,
                                                           majorIntervalList,
                                                           minorIntervalList,
                                                           0);

        acw->setUpKeyCode(upKeyScanCodesList.at(i));
        acw->setDownKeyCode(downKeyScanCodesList.at(i));
        connect(this,SIGNAL(scanCode(int)),acw,SIGNAL(scanCode(int)));
        aoControlwindowList<<acw;


    }





     QHBoxLayout *topRow=new QHBoxLayout;
     QHBoxLayout *bottomRow=new QHBoxLayout;

     QList<QVBoxLayout *> vboxList;
     for(int i=0;i<numberOfSliders;++i)
     {
         QVBoxLayout *vbox=new QVBoxLayout;
         vbox->addWidget(aoControlwindowList.at(i));
         vboxList<<vbox;

     }


     if(numOfSliderRows<=0)
     {
         numOfSliderRows=AnalogControlConstants::DEFAULT_NUMBER_OF_SLIDER_ROWS;
     }


     for(int i=0;i<numberOfSliders/numOfSliderRows;++i)
     {
         topRow->addLayout(vboxList.at(i));
     }
     for(int j=numberOfSliders/numOfSliderRows;j<numberOfSliders;++j)
     {
         bottomRow->addLayout(vboxList.at(j));
     }

QVBoxLayout * VBOX=new QVBoxLayout;

switch(numOfSliderRows)
{
  case 1:
    VBOX->addLayout(topRow);

    break;

  case 2:
  default:
    VBOX->addLayout(topRow);



    VBOX->addLayout(bottomRow);
    break;


}




setLayout(VBOX);

}

/** @brief No key handling (kept for the event filter interface). */
bool AnalogControlPanel::eventFilter(QObject *, QEvent * )
{
  /*  QKeyEvent* key = static_cast<QKeyEvent*>(ev);
    //QKeyEvent *event=static_cast<QKeyEvent *>(ev);
    qDebug()<< key->nativeScanCode();*/

 return false;
}
