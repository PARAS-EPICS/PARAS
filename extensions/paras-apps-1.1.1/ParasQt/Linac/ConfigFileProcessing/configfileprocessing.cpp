// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file configfileprocessing.cpp
 * @brief ConfigFileProcessing implementation.
 */
#include "configfileprocessing.h"
#include<QDateTime>
#include<QMessageBox>
#include<QTextStream>
#include<QDebug>
/** @brief No state. */
ConfigFileProcessing::ConfigFileProcessing(){
}




QStringList ConfigFileProcessing::readFile(QString fileName,QString commentString,
                                           const QString & seperatorString ){
 
    seperator=  seperatorString;
    fileNm=fileName;
    QFile file(fileNm);


                   if(!file.open(QIODevice::ReadOnly)) { /// fail to open file
                       QString tempMessage = QString("QStringList ConfigFileProcessing::readFile(QString fileName,QString commentString) %1 is Read only").arg(fileName);

                       QMessageBox::information(0, "Error", tempMessage + ": " + file.errorString() );
                       QStringList returnStringList;
                       returnStringList<<QDateTime::currentDateTime().toString()+ tempMessage;
                       return returnStringList;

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

                                            /// Extarcting column values and keeping in string list
                                            /// We assume column values are seperated by ","

                                            QStringList fields = line.split(seperator);

                                            QString Temp=fields.at(0);/// checking 0 th column value

                                            Temp.trimmed();/// removing leading and trailing white spaces

                                            if(Temp.contains(commentString) )

                                             {
                                                /// QString("#") Temp.at(0)=='#' checking for comment , we assume # is the comment Character

                                                /// First non white character is # , hence it is a commented line and should not be kept in the list
                                             }

                                            else
                                            {
                                                lineList<<line; /// Keeping whole line as the string in the QStringList.
                                                lineNum++;/// Increasing Line Count.
                                            }
                                   }
                  file.close();

return lineList;

}
	
int ConfigFileProcessing::getParameterCount(QStringList lineList,QString startDelimiter){

 /// Parameter Count is the First valid entry of the file.

 int parameterCount=-1;

 int startCharacterLine=getStartCharacterLineNumber(lineList,startDelimiter);

 if(startCharacterLine>=0){
  QString line=lineList.at(startCharacterLine+1);/// +1 is coming because 0th line is holding startDelimiter(%)

  QStringList fields = line.split(seperator);//line.split(",")

  parameterCount=fields.at(0).toInt();
  validDataRow=fields.at(0).toInt();
  validDataColumn=fields.at(1).toInt();

  //qDebug()<<" +++++++++++Row Count="<<validDataRow<<" Column Count="<<validDataColumn;

     switch(fields.size())
     {
        case 0:
              qDebug()<<QString("File Name:%1 do not contain a valid number after \% string").arg(fileNm);
         break;

        case 1:
          validDataRow=fields.at(0).toInt();
         break;

        case 2:
         validDataColumn=fields.at(1).toInt();
         break;

        default:
         //qDebug()<<QString("File Name:%1  contains too many parameters after \% string ").arg(fileNm);

         break;
     }


 }
 return parameterCount;
	
	
}

int ConfigFileProcessing::getColumnNumber()
{
    return validDataColumn;
}

int ConfigFileProcessing::getStartPositionOfParameters(QStringList lines,QString startDelimiter){
	int startIndex=-1;
    if(getStartCharacterLineNumber(lines,startDelimiter)>=0){
      startIndex=getStartCharacterLineNumber(lines,startDelimiter)+2;
	}
	return startIndex;
}

/**
 * @brief The line after the start delimiter line (the parameter count), or -1.
 */
int ConfigFileProcessing::getPositionOfParametersCount(QStringList lines,QString startDelimiter){
    int index=-1;
    if(getStartCharacterLineNumber(lines,startDelimiter)>=0){
      index=getStartCharacterLineNumber(lines,startDelimiter)+1;
    }
    return index;
}

/** @brief The line whose first field contains `startDelimiter`, or -1. */
int ConfigFileProcessing::getStartCharacterLineNumber(QStringList lineList,QString startDelimiter){
   /// This returns the Line number where the start Character is found.


    int startCharacterLine=-1;
             for(int i=0;i<lineList.size();++i){
                 QString line=lineList.at(i);
                 QStringList fields = line.split(seperator);//","
                 if(fields.at(START_DELIMITER_FIELD_LOCATION).contains(startDelimiter)){
                  startCharacterLine=i;
                  break;
                 }
             }

return startCharacterLine;

}
	
	
