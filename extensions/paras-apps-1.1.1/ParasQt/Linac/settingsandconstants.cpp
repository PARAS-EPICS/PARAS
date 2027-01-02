// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file settingsandconstants.cpp
 * @brief SettingsAndConstants: a singleton key=value map of console settings
 *        (BLANK, SPACE ...), read through getSettngsValue().
 *
 * Implements settingsandconstants.h.
 */
#include "settingsandconstants.h"
#include<SettingFileReader/settingsfilereader.h>
#include<QDebug>


/* This is a Singleton Class. Only one copy of this class will exist. It is created from the main.
 * Any other class or object can access the running copy.
 * This class is designed to hold the Settings and constants.
 * It reads the settings from file ../LEBT_EPICSQT/Settings.ini and assume # as comment character.
 * This class uses the service class SettingsFileReader
 *
 */



bool SettingsAndConstants::instance_exists;
SettingsAndConstants * SettingsAndConstants::_theOnlyInstance;


SettingsAndConstants::SettingsAndConstants( QObject *parent) : QObject(parent)
{
   /*SettingsFileReader fs("/home/arindam/EPICS_QT_Projects/LEBT(EPICSSQT)/LEBT_EPICSQT/Settings.ini",QString("#"));
    settingsKeyValueMap=fs.getKeyValueMap();
    qDebug()<<"Settings file reading and map creation complete.";
    qDebug()<<settingsKeyValueMap;*/

}

const QMap<QString,QString> & SettingsAndConstants::getSettingsMap()
{
    return settingsKeyValueMap;
}

QString SettingsAndConstants::getSettngsValue(const QString & key)
{
    return settingsKeyValueMap.value(key,QString(""));
}

SettingsAndConstants::~SettingsAndConstants()
{

  instance_exists = false;
  delete _theOnlyInstance ;

}


SettingsAndConstants*  SettingsAndConstants::getInstance()
{
    if(!instance_exists)    {
        _theOnlyInstance = new SettingsAndConstants();
        instance_exists = true;
        return _theOnlyInstance;
    }   else    {
        return _theOnlyInstance;
    }
}

void SettingsAndConstants::setEnvironmentVariable(const char * key,const char * val)
{
   qputenv(key,val);
}

void SettingsAndConstants::setKeyValueMap(QMap<QString,QString> map)
{
   settingsKeyValueMap=map;
}
