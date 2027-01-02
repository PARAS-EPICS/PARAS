// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file doutbuttonfactory.cpp
 * @brief DoutButtonFactory implementation: creates a button on first request
 *        and returns the same one afterwards.
 */
#include "doutbuttonfactory.h"
#include<DigitalOut/digitaloutbutton.h>
#include<ConfigFileProcessing/configfileprocessing.h>
#include <QDebug>
bool DoutButtonFactory::instance_exists;
DoutButtonFactory * DoutButtonFactory::_theOnlyInstance;



/** @brief Reads the configuration. */
DoutButtonFactory::DoutButtonFactory(QObject *parent) : QObject(parent)
{
   readConfigFile();

}


/** @brief Forgets the single instance. */
DoutButtonFactory::~DoutButtonFactory()
{

  instance_exists = false;
  delete _theOnlyInstance ;

}


/** @brief The single instance (created on first use). */
DoutButtonFactory*  DoutButtonFactory::getInstance()
{

    if(!instance_exists)    {
        _theOnlyInstance = new DoutButtonFactory();
        instance_exists = true;

        return _theOnlyInstance;
    }   else    {
        return _theOnlyInstance;
    }
}



/** @brief The output widget configured for PV `pvnm`. */
QWidget * DoutButtonFactory::getDoutButton(const QString & pvnm)
{
    checkPvName(pvnm);

    if(doutButtonsMap.contains(pvnm))
    {
        return doutButtonsMap.value(pvnm);
    }
    else
    {

     //   qDebug() <<pvnm<<qgetenv(QString("PRECISION_OF_DISPALY_%1").arg(pvnm).
     //                                  toLocal8Bit().constData());

        qDebug()<<" Not created earlier. Creating";
        DigitalOutButton *doutbtn = new DigitalOutButton(QString(""),0);
        doutbtn->setVariableNameProperty(pvnm);
        doutButtonsMap.insert(pvnm,doutbtn);
        return doutbtn;
    }
}


/** @brief True when `nm` is configured. */
bool DoutButtonFactory::checkPvName(const QString & nm)
{
    if(!pvPropertiesMap.contains(nm))
    {
        qDebug()<<QString(" No entry for %1 is found in file %2. Please enter the detail and restart program. Exiting...").arg(nm).arg("doutsettings.ini");
        exit(0);
    }
    return true;
}


/** @brief Read the digital output configuration file (7 fields per line). */
void DoutButtonFactory::readConfigFile()
{


    static const int TOTAL_FIELD_COUNT=7;
    static const int PARAMETER_NAME_LOCATION=0;
    static const int PV_KEY_LOCATION=1;
    static const int BUTTON_TYPE_LOCATION=2;
    static const int HIGH_TEXT_COLOR_LOCATION=3;
    static const int LOW_TEXT_COLOR_LOCATION=4;
    static const int HIGH_IMAGE_LOCATION=5;
    static const int LOW_IMAGE_LOCATION=6;


    QString iniFilePath;
  //  int numberOfSliders,numOfSliderRows;
    QStringList lineList,doParameterNameList,doParameterPvKeyList,doHighTextColorList,doLowTextColorList,doHighImageList,doLowImageList;
    QList<int> doButtonType;
    int numberOfDigitalOutParameters,positionOfParameterCount;
    int numberOfColumns;





    QByteArray value = qgetenv("INI_FILE_PATH");
    iniFilePath=value.constData();

    QString fileName=QString("%1/Do Channel Settings.csv").arg(iniFilePath);


    QString commentString=QString("#");
    QString delimiterString=QString("%");

    ConfigFileProcessing cfp;



    lineList=cfp.readFile(fileName,commentString);

    numberOfDigitalOutParameters=cfp.getParameterCount(lineList,delimiterString);



    positionOfParameterCount=cfp.getStartPositionOfParameters(lineList,delimiterString);

    numberOfColumns=cfp.getColumnNumber();
    if(numberOfColumns<=0)
    {
       numberOfColumns=TOTAL_FIELD_COUNT;
       qDebug()<<"DoutButtonFactory::readConfigFile()==>Received invalid number of Column. Value is ="
              <<numberOfColumns;
    }






    for(int counter=positionOfParameterCount;counter<numberOfDigitalOutParameters + positionOfParameterCount;++counter)
    {


        QString line=lineList.at(counter);

        QStringList fields = line.split(QString(","));//line.split(",")
        if(fields.size()>=numberOfColumns)
        {
        doParameterNameList<<fields.at(PARAMETER_NAME_LOCATION);
        doParameterPvKeyList<<fields.at(PV_KEY_LOCATION);
        doButtonType<<fields.at(BUTTON_TYPE_LOCATION).toInt();

        doHighTextColorList<<fields.at(HIGH_TEXT_COLOR_LOCATION);
        doLowTextColorList<<fields.at(LOW_TEXT_COLOR_LOCATION);
        doHighImageList<<fields.at(HIGH_IMAGE_LOCATION);
        doLowImageList<<fields.at(LOW_IMAGE_LOCATION);



        pvPropertiesMap[fields.at(PV_KEY_LOCATION)]=fields;
        qDebug()<<fields;
        }
    }

// qDebug()<<doLowImageList<<doHighImageList<<doParameterPvKeyList;


}
