// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file tablewidget.cpp
 * @brief TableWidget implementation: reads the settings and the table database,
 *        then builds one TableInterface page per table.
 */
#include "tablewidget.h"
#include<QHBoxLayout>
#include<QVBoxLayout>
#include<QPainter>
#include<QSettings>
#include<DigitalInWidget/digitalinwidget.h>
#include<settingsandconstants.h>
#include<DigitalOut/doutbuttonfactory.h>
#include<iostream>
#include<QPushButton>
#include<QFileInfo>
#include <linacpaths.h>
#include <QPaintEvent>
#include <QPixmap>
#include <QPen>
#include <QBrush>
#include <QFontMetrics>

/**
 * @brief The paged table: reads the settings and table database and builds the
 *        pages.
 */
TableWidget::TableWidget(QWidget *parent) : QWidget(parent)
{


    readSettings();
    readTableDatabase();
    createStackedWidget();
    setupGUI();





}

/** @brief Set up every page. */
void TableWidget::setupPages()
{

    for(int i=0;i<numberOfTable;++i)// numberOfTable is read in readTableDatabase();
    {
        setupPage(i);
    }
}
/** @brief Set up page `num` from the table database. */
void TableWidget::setupPage(int num)
{



            for( int rowCount=0;rowCount<numberOfRows;++rowCount)
            {

                       /// Setting up column 0
                        if(! tablePvKeys.value(num).at(rowCount).at(COL0).isEmpty())
                        tableList.at(num)->setCellData(rowCount,COL0,
                                                       tablePvKeys.value(num).at(rowCount).at(COL0));


                        /// Setting up column 1 to column 5
                        for(int i=COL1;i<=COL5;++i)
                        {
                      //      std::cerr<<tablePvKeys.value(0).at(rowCount).at(i).toStdString()<<std::endl;

                            if(! tablePvKeys.value(num).at(rowCount).at(i).isEmpty())
                             tableList.at(num)-> setAnalogParameterMonitorPv(rowCount,i,
                                                                             tablePvKeys.value(num).at(rowCount).at(i));
                        }

                        /// Setting up column 6 to column 8
                        for(int i=COL6;i<=COL8;++i)
                        {

                            if(! tablePvKeys.value(num).at(rowCount).at(i).isEmpty())
                                tableList.at(num)->setDiMonitorPv(rowCount,i,
                                                                  tablePvKeys.value(num).at(rowCount).at(i));
                        }




                        for(int i=COL9;i<=COL11;++i)
                        {

                            if(! tablePvKeys.value(num).at(rowCount).at(i).isEmpty())
                                tableList.at(num)
                                     ->setDoutMonitorPv(rowCount,
                                                        i,   /// DO-0, DO-1, DO-2 (the QE version passed COL9 for all three)
                                                       tablePvKeys.value(num).at(rowCount).at(i));




                        }






                    /// Setting tooltip string for name column

                        if(customTooltips.contains(QString("TOOLTIP_TABLE_%1_ROW_%2_COL_%3").arg(num).arg(rowCount).arg(0)))
                        {
                            /*
                             * Custom tooltip  found. Inserting it.
                             */

                            tableList.at(num)->setTooltipString(rowCount,COL0,QString("%1").arg(customTooltips.value(QString("TOOLTIP_TABLE_%1_ROW_%2_COL_%3").arg(num).arg(rowCount).arg(0))));

                        }
                        else
                        {
                            /*
                             * Custom tooltip not found. Keeping it blank.
                             */
                            tableList.at(num)->setTooltipString(rowCount,COL0,QString(""));

                        }

                        /// Setting tooltip string for all other column

                        for (int colCount=COL1;colCount<=COL11;++colCount)
                       {
                        /*
                         * If no pv is defined a blank tooltip is set otherwise ,
                         * name of PV
                         */
                        if(tablePvKeys.value(num).at(rowCount).at(colCount).isEmpty())
                        {
                            if(customTooltips.contains(QString("TOOLTIP_TABLE_%1_ROW_%2_COL_%3").arg(num).arg(rowCount).arg(colCount)))
                            {
                                tableList.at(num)->setTooltipString(rowCount,colCount,QString("%1").arg(customTooltips.value(QString("TOOLTIP_TABLE_%1_ROW_%2_COL_%3").arg(num).arg(rowCount).arg(colCount))));
                            }
                            else
                            {
                                tableList.at(num)->setTooltipString(rowCount,colCount,QString(""));
                            }

                        }
                        else
                        {
                            if(customTooltips.contains(QString("TOOLTIP_TABLE_%1_ROW_%2_COL_%3").arg(num).arg(rowCount).arg(colCount)))
                            {
                                tableList.at(num)->setTooltipString(rowCount,colCount,QString("Pv Name==>%1\n%2").arg(tablePvKeys.value(num).at(rowCount).at(colCount)).arg(customTooltips.value(QString("TOOLTIP_TABLE_%1_ROW_%2_COL_%3").arg(num).arg(rowCount).arg(colCount))));
                            }
                            else
                            {
                                tableList.at(num)->setTooltipString(rowCount,colCount,QString("Pv Name==>%1").arg(tablePvKeys.value(num).at(rowCount).at(colCount)));
                            }
                        }

                      }
            }




        //    DoutButtonFactory *bf = DoutButtonFactory::getInstance();

        //    tableList.at(0)->setCellWidget(2,
                                       //      COL9,bf->getDoutButton(QString("SIM1:BO0B")));

        //    tableList.at(0)->setCellWidget(3,
                                       //      COL9,bf->getDoutButton(QString("SIM1:BO0B")));

}


/** @brief Show page `num`. */
void TableWidget::onSpinboxValueChange(int num)
{
    // This is public slot.
    if(num < 0 || num >= stackedWidget->count())
        return;
    const bool changed = stackedWidget->currentIndex() != num;
    stackedWidget->setCurrentIndex(num);
    if(changed)
        emit pageChanged(num);
}

int TableWidget::pageCount() const
{
    return stackedWidget ? stackedWidget->count() : 0;
}

QString TableWidget::pageTitle(int page) const
{
    return page >= 0 && page < tableName.size() ? tableName.at(page) : QString();
}



/** @brief Read the table settings. */
void TableWidget::readSettings()
{
    /* Private Method:1
     * Description: It reads the configuration settings from Settings file
     */


   // QByteArray value = qgetenv("INI_FILE_PATH");
   // QString iniFilePath=value.constData();
    QString iniFilePath=getIniFilePath();

    QSettings settings(QString("%1/%2").arg(iniFilePath)
                                       .arg(QString("Settings.ini")), QSettings::IniFormat);


    /// Table database: TABLE_ENTRY_DATABASE_FILE_NAME from Settings.ini if that
    /// file exists, else <ini path>/Database/TableDataBase.ini. (The QE
    /// version had /home/radhika/EPICS/QT/LINAC_RFCONTROL/RFControl/Database/
    /// TableDataBase.ini compiled in.)
    fileNameTableDatabase=settings.value("TABLE_ENTRY_DATABASE_FILE_NAME").toString();
    if(fileNameTableDatabase.isEmpty() || !QFileInfo(fileNameTableDatabase).isReadable())
    {
        fileNameTableDatabase = QString("%1/Database/TableDataBase.ini").arg(iniFilePath);
    }

    /// if entry NUMBER_OF_ROWS and/or NUMBER_OF_COLUMNS is not found in the database file ,
    ///default value is taken 30 and 12

    numberOfRows=30;
    numberOfColumns=12;

//settings.setValue("NUMBER_OF_COLUMNS",16);
    /// TO DO : release a signal if NUMBER_OF_ROWS and/ or NUMBER_OF_COLUMNS entry not found

    if(settings.value("NUMBER_OF_ROWS").toInt() > 0 ) numberOfRows=settings.value("NUMBER_OF_ROWS").toInt();
    if(settings.value("NUMBER_OF_COLUMNS").toInt() > 0 ) numberOfColumns=settings.value("NUMBER_OF_COLUMNS").toInt();

//numberOfColumns = 16;
     // if entry TABLE_BORDER_COLOR is not found in the database file , default value is taken teal
    tableBorderColorString=QString("teal");
    if(!settings.value("TABLE_BORDER_COLOR").toString().isEmpty() )
        tableBorderColorString = settings.value("TABLE_BORDER_COLOR").toString();




}


/** @brief Read the table database. */
void TableWidget::readTableDatabase()
{
    /* Private Method:2
     * Description: It reads the table related settings from the Settings file
     */

    QSettings settings(fileNameTableDatabase, QSettings::IniFormat);     // fileNameTableDatabase=QString("/home/arindam/EPICS_QT_Projects/LEBT(EPICSSQT)/LEBT_EPICSQT/Database/TableDataBase.ini");


    if(settings.value("NUM_OF_TABLES").toInt()>0)
    {
      numberOfTable=settings.value("NUM_OF_TABLES").toInt();
    }
    else
    {
        /// if entry NUM_OF_TABLES is not found in the database file ,
        /// default value is taken 1
        numberOfTable=1;
    }


    initialize();


    /// tableName is the QStringlist which is holding the names of the tables

    /* In this initialization process a hash is created which is holding pv keys
     * layed out as per rows. tablePvKeys is the name of the hash whose key is
     * table id and value is all the pvs of that table. In the initialization
     * it is filled with blank strings.
     */

    for(int tableCount=0;tableCount<numberOfTable;++tableCount)
    {
        tableName<<settings.value(QString("TABLE_%1_NAME").arg(tableCount)).toString();

        QList<QStringList> rowPvStringList = tablePvKeys.value(tableCount);

        for( int rowCount=0;rowCount<numberOfRows;++rowCount)
        {
            QStringList pvKeys=rowPvStringList.at(rowCount);
            /// (The QE version wrote TABLE_<n>_ROW_0_COL_3=root:ai1 into this file
            /// here on every start; the table database is now only read.)
            for( int colCount=0;colCount<numberOfColumns;++colCount)
            {

                /// Reading PV
                if(settings.value(QString("TABLE_%1_ROW_%2_COL_%3").arg(tableCount).arg(rowCount).arg(colCount)).toString().isEmpty())
                {
                   /// No Pv is defined for this cell , hence keeping the blank value

                }
                else
                {
                    /// Pv is defined , hence keeping it in a list. Tis list is holding
                    /// all the pvs for row rowCount
                    pvKeys[colCount]=settings.value(QString("TABLE_%1_ROW_%2_COL_%3").arg(tableCount).arg(rowCount).arg(colCount)).toString();
                    
                }

             /// Reading Custom tool tip
                if(settings.value(QString("TOOLTIP_TABLE_%1_ROW_%2_COL_%3").arg(tableCount).arg(rowCount).arg(colCount)).toString().isEmpty())
                {
                   /// No custom tooltip is defined.
                }
                else
                {
                    /// custom tooltip is defined , hence keeping it in a map.
                    customTooltips[QString("TOOLTIP_TABLE_%1_ROW_%2_COL_%3").arg(tableCount).arg(rowCount).arg(colCount)]
                            =settings.value(QString("TOOLTIP_TABLE_%1_ROW_%2_COL_%3").arg(tableCount).arg(rowCount).arg(colCount)).toString();
                }


            }
              /// All the gathered Pvs are now being updated in a QStringlist.

                rowPvStringList[rowCount]=pvKeys;
        }

             ///  QStringlist of Pv names are placed in the hash..

             tablePvKeys[tableCount]=rowPvStringList;
    }
}


/** @brief Read the table database (current format). */
void TableWidget::readTableDatabase_Updated()
{
    /* Private Method:2
     * Description: It reads the table related settings from the Settings file
     */

     settings1=new QSettings("LEHIPA","LEHIPA_GUI");


     // Reading number of Tables
    /* if(settings1.value("NUM_OF_TABLES").toInt()>0)
     {
       numberOfTable=settings1.value("NUM_OF_TABLES").toInt();
     }
     else
     {
         /// if entry NUM_OF_TABLES is not found in the database file ,
         /// default value is taken 1
         numberOfTable=1;
     }


     initialize();*/

}







/** @brief Create the pages. */
void TableWidget::initialize()
{

    /* Private Method:3
     * Description: In this initialization process a hash is created which is holding pv keys
     *              layed out as per rows. tablePvKeys is the name of the hash whose key is
     *              table id and value is all the pvs of that table. In the initialization
     *              it is filled with blank strings.
     */

    //BLANK=QString("");
    SettingsAndConstants *sc=SettingsAndConstants::getInstance();


    BLANK = sc->getSettngsValue(QString("BLANK"));//  QString("");


    for(int tableCount=0;tableCount<numberOfTable;++tableCount)
    {

        QList<QStringList> rowPvStringList;
        for( int rowCount=0;rowCount<numberOfRows;++rowCount)
        {
            QStringList pvKeys;

            for( int colCount=0;colCount<numberOfColumns;++colCount)
            {
                 pvKeys<<BLANK;
            }

          rowPvStringList<<pvKeys;
        }

        tablePvKeys[tableCount]=rowPvStringList;
    }

}

/** @brief Put the pages in a stacked widget. */
void TableWidget::createStackedWidget()
{
    /* Private Method:4
     * Description: In this method stacked widget is created, required numbers of Tableinterface is created
     *              and put in stacked widget.
     *
     *
     *
     */

    stackedWidget = new QStackedWidget;

        for(int i=0;i<numberOfTable;++i)// numberOfTable is read in readTableDatabase();
        {
           TableInterface *ti = new TableInterface(i,this);
           ti->setSize(1920*0.72,800);
           //ti->setId(i);
           tableList<<ti;
           stackedWidget->addWidget(ti);
        }

        stackedWidget->setCurrentIndex(0);/// Selecting 0 page.

        tableList.at(0)->setVisibility(true);/// Seeting 0 pages visibility

}


/** @brief Set the background picture of `pButton`. */
void TableWidget::SetBgImage(QWidget *pButton)
    {
        QPixmap pixmap(":/IMAGES/Res.jpg");
        QPalette palette = pButton->palette();
        palette.setBrush(pButton->backgroundRole(), QBrush(pixmap)); // 1
        QPushButton *pPButton = qobject_cast<QPushButton *>(pButton);
        if (pPButton!=NULL)
              pPButton->setFlat(true);
        pButton->setAutoFillBackground(true);
       pButton->setPalette(palette); // 2

    }


/** @brief Build the widget. */
void TableWidget::setupGUI()
{

    /* Private Method:5
     * Description: In this method stacked widget is created, required numbers of Tableinterface is created
     *              and put in stacked widget. GUI is created in layout and layout is set.
     *
     *
     *
     */



     QHBoxLayout *hbox1=new QHBoxLayout;
     hbox1->setSpacing(0);
     /// Left offset: the table's row-number column and frame, so each button
     /// sits over its column now that the columns stretch with the window.
     QLabel *lbl = new QLabel();
     lbl->setFixedWidth(QFontMetrics(font()).horizontalAdvance(QString("888"))+14);
     hbox1->addWidget(lbl);
    for( int colCount=0;colCount<numberOfColumns;++colCount)
    {
        QPushButton *pushButton = new QPushButton(QString("LLRF%1").arg(colCount+1));
        pushButton->setStyleSheet("background-image:url(:/IMAGES/Res.jpg);font-size: 15px;font-weight: bold; font-family: Arial;color: yellow;");
        pushButton->setFixedSize(45,60);
        /// Equal slot per column, button centred in it (as the columns are).
        hbox1->addStretch(1);
        hbox1->addWidget(pushButton);
        hbox1->addStretch(1);
    }


        QVBoxLayout *vbox1=new QVBoxLayout;

        vbox1->addLayout(hbox1);
        vbox1->addWidget(stackedWidget);

        QVBoxLayout *vbox=new QVBoxLayout;
        vbox->addLayout(vbox1);
        setLayout(vbox);
}





/** @brief Draw the boundary rectangle. */
void TableWidget::paintEvent(QPaintEvent *) //aPaintEvent
{
/// This draws the boundary rectangle

        QPainter painter(this);

        painter.setRenderHint(QPainter::Antialiasing);

        QPen pen=QPen(tableBorderColorString);

        painter.setPen(pen);

        painter.drawRect(0,0,width(),height());
}








