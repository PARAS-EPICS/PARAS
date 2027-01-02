// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file settingsfilereader.cpp
 * @brief SettingsFileReader implementation.
 */
#include "settingsfilereader.h"
#include<QDebug>
#include<QFile>
#include<QFileInfo>
#include<QDateTime>
#include<QTextStream>
#include<QMessageBox>
/**
 * @brief Read key=value file `fullFilePath`, skipping lines starting with
 *        `commentString`.
 */
SettingsFileReader::SettingsFileReader(const QString & fullFilePath,
                                       const QString & commentString,
                                       QObject *parent) : QObject(parent)
{


   if(fullFilePath.isEmpty())
   {
     qDebug()<<" SettingsFileReader::SettingsFileReader==>No File Path Provided.Exiting";
     exit(0);
   }
   else
   {
      //qDebug()<<" File Path===>"<<fullFilePath;
   }

   if(commentString.isEmpty())
   {
       QString cString=QString("#");
       qDebug()<<" SettingsFileReader::SettingsFileReader==>No Comment String Provided.Trying "<<cString;
   }
   else
   {
      //qDebug()<<" Comment String===>"<<commentString;
   }

     readFile(fullFilePath,commentString);
}

/** @brief Read `fileName` into the key/value map. */
void SettingsFileReader::readFile(QString fileName,
                                  QString commentString )
{


    QFileInfo checkFile(fileName);
    if(!checkFile.exists())
    {
     QMessageBox::information(0,
                              "Error",
                              QString("SettingsFileReader::SettingsFileReader==>File %1 not existing.Copy the file and restart. Quiting..")
                              .arg(fileName) );



     exit(0);
    }
    else
    {


    QFile file(fileName);



                   if(!file.open(QIODevice::ReadOnly)) { /// fail to open file
                       QString tempMessage =
                               QString("SettingsFileReader::SettingsFileReader==>QStringList ConfigFileProcessing::readFile(QString fileName,QString commentString) %1 is Read only").arg(fileName);

                       QMessageBox::information(0,
                                                "Error",
                                                tempMessage + ": " + file.errorString() );

                       QStringList returnStringList;

                       returnStringList<<QDateTime::currentDateTime().toString()+ tempMessage;

                   }
                   else{
                     /// file opening successful
                   }


                   int lineNum=0;
                   QStringList lineList;/// Line list is the list of non commented lines. So called "first line" of file will go to 0 th position of list.
                          QTextStream in(&file);

                                  while(!in.atEnd())
                                  {

                                            QString line = in.readLine();/// Reading a row of the csv file

                                            line.trimmed();/// removing leading and trailing white spaces

                                            if(line.contains(commentString) && line.indexOf(commentString)==0 ){/// QString("#")

                                                /// First non white character is # , hence it is a commented line and should not be kept in the list
                                             }

                                            else{
                                                if(!line.isEmpty())
                                                {
                                                lineList<<line; /// Keeping whole line as the string in the QStringList.
                                                //QStringList entryList=line.split("=");

                                                /// KEY_VALUE_SEPERATOR is set as environment variable in main function
                                                /// during the creation of SettingsAndConstants

                                                QStringList entryList=line.split(qgetenv("KEY_VALUE_SEPERATOR"));

                                                settingsMap[entryList.at(KEY_POSITION)]=entryList.at(VALUE_POSITION);
                                                lineNum++;/// Increasing Line Count.
                                                }
                                            }
                                   }
                  file.close();

}


}

/** @brief The key/value map. */
QMap<QString,QString> SettingsFileReader::getKeyValueMap()
{
    // This is public method , via which Key Value map is accessed
    return settingsMap;
}
