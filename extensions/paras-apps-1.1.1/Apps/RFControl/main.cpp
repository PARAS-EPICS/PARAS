// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief RFControl: the RF control console (table + sliders).
 *
 *   RFControl \<config-dir>
 *
 * \<config-dir> holds Settings.ini, the channel CSV files and Database/;
 * it is published to the widgets as INI_FILE_PATH. Without it the program
 * prints a message and exits.
 */
#include "mainwindow.h"
#include<QDebug>
#include <QApplication>
int INI_PATH_LOCATION=1;
int REQUIRED_ARGUMENTS_COUNT=2;
QStringList messageQueue;
#include <linacpaths.h>
int main(int argc, char *argv[])
{
    qputenv("KEY_VALUE_SEPERATOR","=");
    QApplication a(argc, argv);
    QStringList arguments;
     if(argc>0)
     {
        //qDebug()<<"Argument Number="<<argc;
        //qDebug()<<"Arguments="<<a.arguments();

         arguments=a.arguments();
     }
     else
     {
         QString message1=QString("Missing Command Line arguments.Exiting");
        // qDebug()<<message1;
         messageQueue<<message1;

         qDebug()<<messageQueue;
         exit(0);
     }


     if(arguments.size()<REQUIRED_ARGUMENTS_COUNT)
     {
         QString message2=QString("Received less than two arguments.Exiting");

        // qDebug()<<message2;
         messageQueue<<message2;

         QString message3=QString("Argument Count=%1").arg(arguments.size());
         messageQueue<<message3;

         qDebug()<<messageQueue;
         exit(0);
     }

    QByteArray iniFilePath =arguments.at(INI_PATH_LOCATION).toLocal8Bit().constData();
   qputenv("INI_FILE_PATH",iniFilePath);
    MainWindow w;
    w.showMaximized();   /// fills the screen above the taskbar
    return a.exec();
}
/* getIniFilePath() now lives in the ParasQtLinac library (linacpaths.h),
 * which the LINAC widgets use; it still reads INI_FILE_PATH set above. */
