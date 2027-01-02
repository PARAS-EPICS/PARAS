// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file configfileprocessingtest.cpp
 * @brief ConfigFileProcessingTest (configfileprocessingtest.h).
 */
#include "configfileprocessingtest.h"
#include"configfileprocessing.h"
//#include<globalsettings.h>
#include<QDebug>

#include<QDateTime>

/// This class is the test class for the config file processing
ConfigFileProcessingTest::ConfigFileProcessingTest()
{

   // GlobalSettings *gs=GlobalSettings::getInstance();/// this is
    ConfigFileProcessing cfp;

    QString fileName=QString("Pages.csv");//gs->getPath()+
    QString commentString=QString("#");
    QString delimiterString=QString("%");

    qDebug()<<QDateTime::currentDateTime().toString() + "  Result of Config File Test@@@@@@";
    qDebug()<<"Results of Config File Processing.File Content StringList==>"<<cfp.readFile(fileName,commentString);
    qDebug()<<"Results of Config File Processing. Get Parameter Count==>"<<cfp.getParameterCount(cfp.readFile(fileName,commentString),delimiterString);
    qDebug()<<"Results of Config File Processing. Get start Character Line Number==>"<<cfp.getStartCharacterLineNumber(cfp.readFile(fileName,commentString),delimiterString);
    qDebug()<<"Results of Config File Processing. Get start Position of Parameters==>"<<cfp.getStartPositionOfParameters(cfp.readFile(fileName,commentString),delimiterString);
    qDebug()<<"Results of Config File Processing. Get  Position of Parameters count==>"<<cfp.getPositionOfParametersCount(cfp.readFile(fileName,commentString),delimiterString);
}
