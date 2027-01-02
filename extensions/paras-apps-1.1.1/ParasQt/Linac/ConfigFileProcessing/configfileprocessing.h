/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file configfileprocessing.h
 * @brief ConfigFileProcessing: reads a separator-delimited text file (the
 *        channel CSVs) into a list of lines, skipping lines whose first field
 *        contains the comment string.
 *
 * A file that cannot be opened is reported in a message box.
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef LOGGER_H
#define LOGGER_H
#include"configfileprocessing.h"
#include<QString>
#include<QStringList>
#include<QFile>

/** @brief Reads the sections of the console's CSV configuration files. */
class ConfigFileProcessing 
{
    
public:
   
    explicit ConfigFileProcessing();

    /// This will read the file provided by full file name and
    /// will return the lines, not started with commentString, as stringlist
    QStringList readFile(QString fileName,QString commentString,const QString & seperatorString = ",");

    /// This will search startdelimiter and will fetch the next location value and return as int.
	int getParameterCount(QStringList lines,QString startDelimiter);

    /// This will return the position in the QStringList lines , from where paramertes are starting
	int getStartPositionOfParameters(QStringList lines,QString startDelimiter);

    int getStartCharacterLineNumber(QStringList lineList,QString startDelimiter);

    int getPositionOfParametersCount(QStringList lines,QString startDelimiter);

    /// Returns the number of column defined after the row number in the file.
    int getColumnNumber();
private:
    

   static const int START_DELIMITER_FIELD_LOCATION=0;
   QString seperator;
   QString fileNm;

   int validDataRow,validDataColumn;

};

#endif // LOGGER_H
