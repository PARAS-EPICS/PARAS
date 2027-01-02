// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file doutbuttondetails.cpp
 * @brief DoutButtonDetails implementation.
 */
#include "doutbuttondetails.h"
#include<ConfigFileProcessing/configfileprocessing.h>
#include<QDebug>


bool DoutButtonDetails::instance_exists;
DoutButtonDetails * DoutButtonDetails::_theOnlyInstance;




/** @brief Reads the configuration. */
DoutButtonDetails::DoutButtonDetails(QObject *parent) : QObject(parent)
{
   readConfigFile();

}


/** @brief Forgets the single instance. */
DoutButtonDetails::~DoutButtonDetails()
{

  instance_exists = false;
  delete _theOnlyInstance ;

}


/** @brief The single instance (created on first use). */
DoutButtonDetails*  DoutButtonDetails::getInstance()
{

    if(!instance_exists)    {
        _theOnlyInstance = new DoutButtonDetails();
        instance_exists = true;

        return _theOnlyInstance;
    }   else    {
        return _theOnlyInstance;
    }
}


/** @brief Field `parameter` of the button of PV `pvnm`. */
QString DoutButtonDetails::getDoutButtonParameter(const QString & pvnm,int parameter)
{
    checkPvName(pvnm);

    QString returnString;
    if(pvPropertiesMap.contains(pvnm))
    {

        if( parameter>0 && parameter<TOTAL_FIELD_COUNT )
         {
            returnString= pvPropertiesMap.value(pvnm).at(parameter);
        }
        else
        {
            returnString=QString("Invalid Parameter");
            qDebug()<<returnString;
        }
    }
    else
    {

     //   qDebug() <<pvnm<<qgetenv(QString("PRECISION_OF_DISPALY_%1").arg(pvnm).
     //                                  toLocal8Bit().constData());

        returnString=QString("Wrong Pv Name");
        qDebug()<<returnString<<" = "<<pvnm;




    }

return returnString;
}










/** @brief True when `nm` is configured. */
bool DoutButtonDetails::checkPvName(const QString & nm)
{
    if(!pvPropertiesMap.contains(nm))
    {
        qDebug()<<QString("DoutButtonDetails::checkPvName()==> No entry for %1 is found in file %2. Please enter the detail and restart program. Exiting...").arg(nm).arg(fileName);
      //  exit(0);
    }
    return true;
}


/** @brief Read the digital output configuration file. */
void DoutButtonDetails::readConfigFile()
{





    QString iniFilePath;
  //  int numberOfSliders,numOfSliderRows;
    QStringList lineList,doParameterNameList,doParameterPvKeyList,doHighTextColorList,doLowTextColorList,doHighImageList,doLowImageList;
    QList<int> doButtonType;
    int numberOfDigitalOutParameters,positionOfParameterCount;
    int numberOfColumns;





    QByteArray value = qgetenv("INI_FILE_PATH");
    iniFilePath=value.constData();

    fileName=QString("%1/Do Channel Settings.csv").arg(iniFilePath);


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
       // qDebug()<<fields;
        }
    }

// qDebug()<<doLowImageList<<doHighImageList<<doParameterPvKeyList;


}
