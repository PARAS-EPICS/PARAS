// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file tableinterface.cpp
 * @brief TableInterface implementation.
 *
 * Digital outputs come from the DoutButtonFactory; values are shown through
 * PvMonitors.
 */
#include "tableinterface.h"
#include<QHBoxLayout>
#include<QVBoxLayout>
#include<QSpinBox>
#include<QStringList>
#include<QHeaderView>
#include<QSettings>
#include<QTimer>
#include<QTime>
#include<QPainter>

#include<QDebug>
#include<QDateTime>
#include<QtGlobal>
#include<globalconstants.h>

#include<pvmonitorfactory.h>

#include<settingsandconstants.h>


#include<DigitalOut/doutbuttonfactory.h>
#include <QPaintEvent>
#include <QHeaderView>
#include <QSizePolicy>
DoutButtonFactory *bf;// = DoutButtonFactory::getInstance();


/** @brief Table page `ID`. */
TableInterface::TableInterface(int ID, QWidget *parent) :
    QWidget(parent),id(ID)
{

    setObjectName(QString("Table%1").arg(id));

    bf = DoutButtonFactory::getInstance();

    SettingsAndConstants *sc=SettingsAndConstants::getInstance();


    blankString = sc->getSettngsValue(QString("BLANK"));//  QString("");
    blankSpace  = sc->getSettngsValue(QString("SPACE"));//  QString(" ");


    isVisible=false;/// initialy table is invisible. it can be made visible by spin box change.







          defaultParameterValues();
          loadSettings();

          createTable();


          createDoutButtons();
          hideDoutButtons();





       QHBoxLayout *hBox2=new QHBoxLayout;
       hBox2->addWidget(table);
       setLayout(hBox2);



}

/** @brief Nothing extra to free. */
TableInterface::~TableInterface()
{
  //delete spinbox ;
}




/** @brief Create the table. */
void TableInterface::createTable()
{



    table = new GeneralPurposeTable(numberOfRows,numberOfColumns,this);




    table->setHorizontalHeaderLabels(horHeaderLabels);// horHeaderLabels is set in loadSettings()


    // Setting stylesheet string to achieve alternate row color.
    ssString=QString("background-color:%0;alternate-background-color:%1;")
                    .arg(rowColorString)
                    .arg(alternateRowColorString);

    table->setStyleSheet(ssString);

    
    table->verticalHeader()->setVisible(true); // Hiding Row number headers


    emit logMessage(QString("TableInterface::createTable()==>Table creation complete.Exiting"));


}



/** @brief Read the fonts (INI_FILE_PATH). */
void TableInterface::setFonts()
{


    QByteArray value = qgetenv("INI_FILE_PATH");
    QString iniFilePath=value.constData();


    /// Reading types of the button.
    QSettings settings(QString("%1/%2").arg(iniFilePath).arg(QString("TableCellDetailsSettings.ini")), QSettings::IniFormat);

    QString defaultColor=settings.value(QString("Default_Color")).toString();





    //QColor cl=QColor(200,100,100);
    for(int rCount=0;rCount<numberOfRows/*Since Counting starts from 0 */;++rCount)
    {

        QString key=QString("CELL_T%1_R%2_C%3").arg(id).arg(rCount).arg(1);
        QString val=settings.value(key).toString();
        if(val.isEmpty())
        {
            table->setCellFontColor( rCount,1,QColor(defaultColor));
        }
        else
        {
             table->setCellFontColor( rCount,1,QColor(val));
        }

       // table->setCellFontColor( rCount,1,cl);
        callCount++;
    }
    aofontColorsSet=true;
    //qDebug()<<"call Count="<<callCount;
}



/** @brief Create the digital output buttons in their cells. */
void TableInterface::createDoutButtons()
{

  /// This function sets up the Dout Buttons. this function is called from constructor.
  /// This button is kept hidden during creation.

    for(int rCount=0;rCount<numberOfRows;rCount++) /// Since Counting starts from 0 so rCount<(30-1)
     {

         /// Creating DOout buttons
          DigitalOut * do0 = new DigitalOut(QString("DO_%1_%2_%3").arg(id).arg(rCount).arg(DOUT_0_COL),0);
          DigitalOut * do1 = new DigitalOut(QString("DO_%1_%2_%3").arg(id).arg(rCount).arg(DOUT_1_COL),0);
          DigitalOut * do2 = new DigitalOut(QString("DO_%1_%2_%3").arg(id).arg(rCount).arg(DOUT_2_COL),0);

        //  DigitalOutButton * do0 = new DigitalOutButton(QString("DO_%1_%2_%3").arg(id).arg(rCount).arg(DOUT_0_COL),0);
        //  DigitalOutButton * do1 = new DigitalOutButton(QString("DO_%1_%2_%3").arg(id).arg(rCount).arg(DOUT_1_COL),0);
        //  DigitalOutButton * do2 = new DigitalOutButton(QString("DO_%1_%2_%3").arg(id).arg(rCount).arg(DOUT_2_COL),0);






          /// Hiding DOout buttons
          do0->hideWidget(true);
          do1->hideWidget(true);
          do2->hideWidget(true);


          /// Placing DOut Buttons in the List.
          buttonListDOut0<<do0;
          buttonListDOut1<<do1;
          buttonListDOut2<<do2;



          table->setCellWidget(rCount,DOUT_0_COL,do0);



          table->setCellWidget(rCount,DOUT_1_COL,do1);
          table->setCellWidget(rCount,DOUT_2_COL,do2);

         // table->setRowHeight(rCount,qMax(qMax(do0->height(),do1->height()),do2->height()));

       /// This is done to match the buttons background color with table cell's background color
          if(rCount%2==1)
          {
             do0->setStyleSheet(QString("background-color:%1;").arg(alternateRowColorString));
             do1->setStyleSheet(QString("background-color:%1;").arg(alternateRowColorString));
             do2->setStyleSheet(QString("background-color:%1;").arg(alternateRowColorString));
          }
          else
          {
              do0->setStyleSheet(QString("background-color:%1;").arg(rowColorString));
              do1->setStyleSheet(QString("background-color:%1;").arg(rowColorString));
              do2->setStyleSheet(QString("background-color:%1;").arg(rowColorString));
          }


          do0->setZeroStateTextColor(doutButtonZeroStateTextColor);
          do0->setOneStateTextColor(doutButtonOneStateTextColor);

          do1->setZeroStateTextColor(doutButtonZeroStateTextColor);
          do1->setOneStateTextColor(doutButtonOneStateTextColor);

          do2->setZeroStateTextColor(doutButtonZeroStateTextColor);
          do2->setOneStateTextColor(doutButtonOneStateTextColor);
    }


    emit logMessage(QString("TableInterface::createDoutButtons()==>Dout buttons created successful."));

    // creationLog<<QDateTime::currentDateTime().toString("hh:mm:ss:zzz")+ QString("\t Dout buttons creation successful");
}




/** @brief Set the id. */
void TableInterface::setId(int num)
{

   /// This is called only once from MainWindow::createTables().


    id=num;/// id is set.
    setObjectName(QString("Table%1").arg(id));

    /// Creating Dout Button and Hiding them. They will be un hidden during cell setup
  //  createDoutButtons();
 //   hideDoutButtons();

}




/** @brief Hide the digital output buttons. */
void TableInterface::hideDoutButtons()
{
/// Hiding Dout Buttons
    for(int rCount=0;rCount<numberOfRows/*Since Counting starts from 0 */;++rCount)
    {
        table->cellWidget(rCount,DOUT_0_COL)->hide();
        table->cellWidget(rCount,DOUT_1_COL)->hide();
        table->cellWidget(rCount,DOUT_2_COL)->hide();
    }


}






/** @brief Set the value of cell (`r`, `c`). */
void TableInterface::setCellData(int r , int c, QVariant val)// r=row num , c=col num , val = value for cell
{

    /// This method is supposed to be called by TableWidget::setupPage
    /// Via this public slot a particular cell is populated with data
    if((r>=0 && r<numberOfRows) && (c>=0 && c<numberOfColumns))
    {
         table->setCellData(r,c,val);

    }
    else
    {
        emit logMessage(QString("TableInterface::setCellData==>invalid row or Col num for table %1.").arg(id));

    }

}


/** @brief Set the tooltip of cell (`rowNum`, `colNum`). */
void  TableInterface::setTooltipString(int rowNum,int colNum, const QString & txt)
{
  /// Key must be in format R1C1 format

    if(rowNum>=0 && colNum>=0 )
       {

           tooltipString[QString("R%1C%2").arg(rowNum).arg(colNum)]=txt;
           table->setCellTooltip(rowNum,colNum,txt);
       }
}





/** @brief Size the table to `w` x `h`. */
void TableInterface::setSize(int w,int h)
{
/// This is called from the main window to setup the size of the table.
/// It used to fix the table at w x h (TableWidget passes 1920*0.72 x 800),
/// which left empty bands beside it on a wide window and pushed the panel
/// below it off a shorter screen. Now the table fills the space its layout
/// gives it; w x h is only its preferred size.

    (void)w; (void)h;
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    table->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    table->setMinimumSize(0,0);

    /// Columns share the width equally (as the fixed (w-15)/numberOfColumns
    /// widths did) and follow the window width.
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);

    for(int j=0;j<numberOfRows;++j)
    {
     //table->setRowHeight(j,rh);
     table->setRowHeight(j,table->cellWidget(j,DOUT_0_COL)->height()+10);
    }


}

void TableInterface::setCellWidget(int r,int c, QWidget * w)
{
   table->setCellWidget(r,c,w);
}




/** @brief Show or hide the page. */
void TableInterface::setVisibility(bool status)

{
    /// Through this slot Visibility of a table page is set.
    /// Isvisible is false if the table is not visible table in the stack widget.
    isVisible=status;
}








/** @brief Update the cells that have a PV. */
void TableInterface::updateTableCells()
{
  /// This slot will update the cells for which there exists a PVId.

    if(isVisible) /// If table is not visible it will skip
    {


    }


}



/** @brief Not used. */
void  TableInterface::onSpinBoxValueChange(int )
{

}


/** @brief Fill column 0 with the instrument names. */
void  TableInterface::setupNameColumn()
{

/// This fills up the 0 th Column , which holds the name of the instrument. Called only once in program
/// life cycle.

 /// Setting up name column
   int MIN_ROW=numberOfRows;//qMin(instrumentIndexList.size(),static_cast<int>(30));

   for(int rowCount=0;rowCount<MIN_ROW ;++rowCount)
   {
      /// Looping over all rows from 0 to MIN_ROW

      setCellData(rowCount,NAME_COLUMN, blankString);


   }

   /// Updating on creation log
   //creationLog<<QString("Name Column Set up is complete");
   emit logMessage(QString("Name Column Set up is complete"));


}

/** @brief Show digital output PV `pvnm` in cell (`row`, `col`). */
void  TableInterface::setDoutMonitorPv(int row,int col,QString pvnm)
{
/// This method is supposed to be called by TableWidget::setupPage


    if(col== DOUT_0_COL)
    {
        buttonListDOut0.at(row)->setVariableNameProperty(pvnm);
        buttonListDOut0.at(row)->hideWidget(false);
    }
    else if (col==DOUT_1_COL)
    {
        buttonListDOut1.at(row)->setVariableNameProperty(pvnm);
        buttonListDOut1.at(row)->hideWidget(false);
    }
    else if(col== DOUT_2_COL)
    {

         buttonListDOut2.at(row)->setVariableNameProperty(pvnm);
         buttonListDOut2.at(row)->hideWidget(false);
         //  qDebug()<<row<<col<<pvnm;
     }


  // setCellWidget(row,col,bf->getDoutButton(pvnm));

}

/** @brief Show digital input PV `pvnm` in cell (`row`, `col`). */
void TableInterface::setDiMonitorPv(int row,int col,QString pvnm)
{
    /// This method is supposed to be called by TableWidget::setupPage

    PvMonitorFactory *pvMonitorFactory=PvMonitorFactory::getInstance();
    PvMonitor *pvm=pvMonitorFactory->getPvMonitor(pvnm);//new PvMonitor(pvnm,this);
    connect(pvm,SIGNAL(dataAvailable(QString,QString)),this,SLOT(updateDi(QString,QString)));
    connect(pvm,SIGNAL(connectionChanged(QString,bool)),this,SLOT(onConnectionChanged(QString,bool)));

    diNameHash[pvnm]=pvm;

    allPvList<<pvm;

    /* A PV may be in different cells. We need to creat a
     * hash which contains location of a pv in its different co ordinates.
     */

    QPair<int,int> location;
    location.first=row;
    location.second=col;
    QList< QPair< int , int> > temp1=diCoordinateHash1.value(pvnm);
    temp1<<location;
    diCoordinateHash1[pvnm]=temp1;


}
/** @brief A new digital input value: update its cells. */
void TableInterface::updateDi(QString data,QString pvn)
{


   QList< QPair< int , int> > temp1=diCoordinateHash1.value(pvn);
   for(int i=0;i<temp1.size();++i)
   {

      /// Getting integer value of Data. If data is one , that is true state
      /// Showing it with red color otherwise with gray color

       if(diNameHash.value(pvn)->getIntegerValue()==0)
        {
           table->setCellFontColor(temp1.at(i).first,temp1.at(i).second,QString("gray"));
        }
        else
        {
           table->setCellFontColor(temp1.at(i).first,temp1.at(i).second,QString("red"));

        }

       /// Setting the data
       setCellData(temp1.at(i).first,temp1.at(i).second,data);

   }
}



void TableInterface::setAnalogParameterMonitorPv(int row,int col,QString pvnm)
{
    /// This method is supposed to be called by TableWidget::setupPage


    PvMonitorFactory *pvMonitorFactory=PvMonitorFactory::getInstance();
    PvMonitor *pvm=pvMonitorFactory->getPvMonitor(pvnm);//new PvMonitor(pvnm,this);
    connect(pvm,SIGNAL(dataAvailable(QString,QString)),this,SLOT(updateAi(QString,QString)));
    connect(pvm,SIGNAL(connectionChanged(QString,bool)),this,SLOT(onConnectionChanged(QString,bool)));

    aiNameHash[pvnm]=pvm;
    allPvList<<pvm;

    ///* A PV may be in different cells. We need to creat a
    /// * hash which contains location of a pv in its different co ordinates.
    ///  */

    QPair<int,int> location;
    location.first=row;
    location.second=col;
    QList< QPair< int , int> > temp1=aiCoordinateHash1.value(pvnm);
    temp1<<location;
    aiCoordinateHash1[pvnm]=temp1;


}




/** @brief A new analog input value: update its cells. */
void TableInterface::updateAi(QString ,QString pvn)
{

   /// Setting up data
    QString data=QString("%1 %2").arg(roundedValue(aiNameHash.value(pvn)->getFloatingValue()))
                                 .arg(aiNameHash.value(pvn)->getUnit());



   /// Creating list of all coordinates where this pv is present
    QList< QPair< int , int> > temp1=aiCoordinateHash1.value(pvn);

    /// Iterating over the list and setting the value.
    for(int i=0;i<temp1.size();++i)
    {
      /*  if(temp1.at(i).second==1)
        {
            table->setCellFontColor(temp1.at(i).first,temp1.at(i).second,QColor(200,200,100));
        }
        else if(temp1.at(i).second==2)
        {
            table->setCellFontColor(temp1.at(i).first,temp1.at(i).second,QColor(100,200,200));

        }
        else if(temp1.at(i).second==3)
        {
            table->setCellFontColor(temp1.at(i).first,temp1.at(i).second,QColor(150,50,150));

        }*/

        if(!aofontColorsSet)
        {
            setFonts();
        }
        setCellData(temp1.at(i).first,temp1.at(i).second,data);

    }



}



/** @brief `val` with `prec` decimals. */
QString   TableInterface::roundedValue(float val,int prec)/// Default value of prec is 3, defined in .h file
{
    QString tempValue;

    if(val<0.01 || val>=1000 )
    {
        /// If value is very small , as is the case with the vacuum values
        /// we are forming string in engineering notation
        tempValue.setNum(val, 'G', 1+prec);
    }

   else
    {
       tempValue.setNum(val, 'f', prec);
    }


return tempValue;
}



/** @brief Set up the analog input columns. */
void  TableInterface::setupAiColumns()
{

    /// This fills up the AI-0 to AI-3 .
    /// Called only once in program life cycle.


 /// Setting up Ai columns

   emit logMessage(QString("TableInterface::setupAiColumns()==>AI Columns Set up is complete for table %1.").arg(id));

}

/** @brief Set up the analog output columns. */
void  TableInterface::setupAoColumns()
{
   emit logMessage(QString("TableInterface::setupAoColumns()==>AO Columns Set up is complete for table %1.").arg(id));

}




/** @brief Set up the digital input columns. */
void  TableInterface::setupDiColumns()
{
       emit logMessage(QString("TableInterface::setupDiColumns()==>DI Columns Set up is complete for table %1.").arg(id));
}







/** @brief The default parameters. */
void  TableInterface::defaultParameterValues()
{
    /// theses are default parameters for the table interface

   // rowNum=40;
  //  colNum=12;

    singleColWidth=80;
    singleRowHeight=20;

    DOUT_0_COL=9;
    DOUT_1_COL=10;
    DOUT_2_COL=11;

    numberOfTables=2;

    numOfButtonsPerRow=3;
    numOfButtons=rowNum*numOfButtonsPerRow;



        alternateRowColorRed=DEFAULT_ALTERNATE_ROW_COLOR_RED;
        alternateRowColorGreen=DEFAULT_ALTERNATE_ROW_COLOR_GREEN;
        alternateRowColorBlue=DEFAULT_ALTERNATE_ROW_COLOR_BLUE;

        refreshTime=250; /// milli Sec

        horHeaderLabel<<QString("Name")<<QString("AO-0")<<QString("AO-1")<<QString("AI-0")<<QString("AI-1")<<QString("AI-2")
                 <<QString("DI-0")<<QString("DI-1")<<QString("DI-2")<<QString("DO-0")<<QString("DO-1")<<QString("DO-2");


       // creationLog<<QDateTime::currentDateTime().toString("hh:mm:ss:zzz")+ QString("\t TableInterface default values loaded");

aofontColorsSet=false;
callCount=0;
        emit logMessage(QString("TableInterface::defaultParameterValues()==>TableInterface default values loaded.Exiting."));

}


/** @brief Read the table settings. */
void  TableInterface::loadSettings()
{
    /// This function loads the table related settings from the global setting
    /// which stores the value reading TableSettings.ini at startup
    ///
    ///
    ///

    QByteArray value = qgetenv("INI_FILE_PATH");
    QString iniFilePath=value.constData();
    QSettings settings(QString("%1/%2").arg(iniFilePath).arg(QString("Settings.ini")), QSettings::IniFormat);


    numberOfRows=30; // read it from config file
    numberOfColumns=12;
    rowColorString=QString("seashell");
    alternateRowColorString=QString("snow");

    if(settings.value("NUMBER_OF_ROWS").toInt() > 0 ) numberOfRows=settings.value("NUMBER_OF_ROWS").toInt();
    if(settings.value("NUMBER_OF_COLUMNS").toInt() > 0 ) numberOfColumns=settings.value("NUMBER_OF_COLUMNS").toInt();


    if(!settings.value("ROW_COLOR").toString().isEmpty() )             rowColorString          = settings.value("ROW_COLOR").toString();
    if(!settings.value("ALTERNATE_ROW_COLOR").toString().isEmpty() )   alternateRowColorString = settings.value("ALTERNATE_ROW_COLOR").toString();



    doutButtonZeroStateTextColor=QString("black");
    doutButtonOneStateTextColor=QString("black");

    if(!settings.value("DOUT_BUTTON_ZERO_STATE_TEXT_COLOR").toString().isEmpty() )             doutButtonZeroStateTextColor          = settings.value("DOUT_BUTTON_ZERO_STATE_TEXT_COLOR").toString();
    if(!settings.value("DOUT_BUTTON_ONE_STATE_TEXT_COLOR").toString().isEmpty() )              doutButtonOneStateTextColor           = settings.value("DOUT_BUTTON_ONE_STATE_TEXT_COLOR").toString();

    //qDebug()<<QString("TABLE_COLUMN_NAMES=====>")<<settings.value("TABLE_COLUMN_NAMES").toString();

    defaultHorHeaderLabels=settings.value("TABLE_COLUMN_NAMES").toString().split(",");

    horHeaderLabels=settings.value(QString("TABLE_%1_COLUMN_NAMES").arg(id)).toString().split(",");

    if(horHeaderLabels.size()==1) // QString("TABLE_%1_COLUMN_NAMES").arg(id) is not defined in the database, hence only entry will be a blank string
    {
        horHeaderLabels=defaultHorHeaderLabels;
    }


    // qDebug()<<QString("TABLE_COLUMN_NAMES=====>")<<defaultHorHeaderLabels<<"\n"<<horHeaderLabels;
}


void TableInterface::onConnectionChanged(QString pvn,bool state)
{

    //qDebug()<<"===>"<<pvn<<state;
    if(aiCoordinateHash1.contains(pvn))
    {
        for(int i=0;i<aiCoordinateHash1.value(pvn).size();++i)
        {
            QList<QPair<int,int> > locations =aiCoordinateHash1.value(pvn);

            //qDebug()<<locations;

            for(int i=0;i<locations.size();++i)
            {
                if(state)
                {

                    table->setCellFontColor(locations.at(i).first,
                                            locations.at(i).second,
                                            QString("blue")
                                            );
                }
                else
                {

                    table->setCellFontColor(locations.at(i).first,
                                            locations.at(i).second,
                                            QString("grey")
                                            );
                }
            }
        }


    }
    else if(diCoordinateHash1.contains(pvn))
    {
        for(int i=0;i<diCoordinateHash1.value(pvn).size();++i)
        {
            QList<QPair<int,int> > locations =diCoordinateHash1.value(pvn);

            for(int i=0;i<locations.size();++i)
            {
            if(state)
            {
               table->setCellFontColor(locations.at(i).first,
                                       locations.at(i).second,
                                       QString("blue")
                                       );
            }
            else
            {
              table->setCellFontColor(locations.at(i).first,
                                      locations.at(i).second,
                                      QString("grey")
                                      );
            }
            }
        }
    }


}

/** @brief Draw the boundary rectangle. */
void TableInterface::paintEvent(QPaintEvent *)//aPaintEvent
{
/// This draws the boundary rectangle
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::black);
        painter.drawRect(0,0,width(),height());
}




/*void TableInterface::refreshFromAiDataList(const QStringList & lst)
{



    /// This is a slot
    /// When value change in the class aiInfo , ainInfo releases the signal processedAiData(QStringList).
    /// refreshFromAiDataList(QStringList) slot is called against that signal to update text in the table cell.

    /// This slot is receiving const QStringList reference because in this slot we are not modifying the list
    /// Only reading the list.

    /// From the linear list block of AI_PER_ROW data is extracted and for a particular row AI_PER_ROW numbers of
    ///  AI columns are populated.


    int row=0;
    for(int i=0;i<lst.size();++i)
    {


        /// col should be varied from (AI_0_COLUMN) to (AI_0_COLUMN + AI_PER_ROW-1)

        setCellData(row,AI_0_COLUMN+(i%AI_PER_ROW),
                    lst.at(i)+ blankSpace
                     + aiIndexToUnitMap.value(aiIndexes.at(i)));


        /// from 0 to AI_PER_ROW-1 row must remain fixed and then be incremented by 1.

        if((i%AI_PER_ROW)==(AI_PER_ROW-1))
        {
            row++;
        }

    }
}

void TableInterface::refreshFromAoDataList(const QStringList & lst)
{

//qDebug()<<"TableInterface::refreshFromDiDataList"<<lst;

int row=0;
for(int i=0;i<lst.size();++i)
{

/// col should be varied from AO_0_COLUMN to AO_0_COLUMN+ AO_PER_ROW-1
    setCellData(row,AO_0_COLUMN+i % AO_PER_ROW,
                lst.at(i)+ blankSpace + aoIndexToUnitMap.value(aoIndexes.at(i)));

/// from 0 to AO_PER_ROW-1 row must remain fixed and then be incremented by 1.
    if((i % AO_PER_ROW)==(AO_PER_ROW-1))
    {
        row++;
    }

}

}*/
/*void TableInterface::createMessageLogger()
{
   // mesgLogger=GlobalMessageLogger::getInstance();
    //connect(this,SIGNAL(logMessage(QString)),mesgLogger,SLOT(setMessage(QString)));
}*/
/*void TableInterface::refreshFromDiDataList(const QStringList & lst)
{
    /// This is a slot
    /// When value change in the class dinInfo , dinInfo releases the signal currentStateText(QStringList).
    /// refreshFromDiDataList(QStringList) slot is called against that signal to update text in the table cell.

    /// This slot is receiving const QStringList reference because in this slot we are not modifying the list
    /// Only reading the list.
    //qDebug()<<"TableInterface::refreshFromDiDataList"<<lst;

    /// From the linear list block of DI_PER_ROW data is extracted and for a particular row and DI_PER_ROW numbers of
    ///  DI columns are populated.


    int row=0;
    for(int i=0;i<lst.size();++i)
    {
        /// col should be varied from DI_0_COLUMN to DI_0_COLUMN + DI_0_COLUMN-1

           setCellData(row,DI_0_COLUMN+i%DI_PER_ROW,lst.at(i));

            /// from 0 to DI_PER_ROW-1 row must remain fixed and then be incremented by 1.
                if(i%DI_PER_ROW==DI_PER_ROW-1)
                {
                     row++;
                }
    }
}*/
