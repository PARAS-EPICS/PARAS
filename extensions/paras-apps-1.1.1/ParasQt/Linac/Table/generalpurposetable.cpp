// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file generalpurposetable.cpp
 * @brief GeneralPurposeTable: a QTableWidget with the console's fonts and
 *        colours (FONT_* keys of Settings.ini).
 *
 * Implements generalpurposetable.h.
 */
#include "generalpurposetable.h"
#include<QHeaderView>
#include<QMessageBox>
#include<QStringBuilder>
//#include<utility_functions.h>
//#include<QDebug>
#include<QSettings>
#include <QTableWidgetItem>
/** @brief Nothing to free. */
GeneralPurposeTable::~GeneralPurposeTable()
{

}


/** @brief A table of the default size. */
GeneralPurposeTable::GeneralPurposeTable(QWidget *parent) :
    QTableWidget(parent),
    tableId(DEFAULT_TABLLE_ID),
    rowNum(DEFAULT_ROW_COUNT),
    colNum(DEFAULT_COL_COUNT)
{

    //gs =GlobalSettings::getInstance();
    //createMessageLogger();
    //loadDefaultValues();
    createTable();
}

/** @brief A table of `rw` rows and `cl` columns. */
GeneralPurposeTable::GeneralPurposeTable(int rw, int cl  , QWidget *parent ):
        QTableWidget(parent),tableId(DEFAULT_TABLLE_ID)
{
    //gs =GlobalSettings::getInstance();
   // createMessageLogger();
    if(rw>0 && cl>0)
    {
    rowNum=rw;
    colNum=cl;

    loadDefaultValues();
    loadSettings();
    createTable();
    }
    else
    {
        emit logMessage(QString("GeneralPurposeTable::GeneralPurposeTable(int rw, int cl  , QWidget *parent )==>Received negative row or/and column count.Exiting"));

        //QMessageBox::information(0, "Error at GeneralPurposeTable Constructor" ,"Received negative row or/and column count.Exiting",QMessageBox::Ok);
       // showFatalErrorMessage(QString("Error at GeneralPurposeTable Constructor"),QString("Received negative row or/and column count.Exiting"));

        exit(0);
    }
}





 /////////////////////////
 /// \brief GeneralPurposeTable::setTableId  In case of mutiple tables , tableId holds the id of table which is presently visible.
 /// \param id must be non negative(>=0)
 ///

void GeneralPurposeTable::setTableId( int id)
{

    if(id>=0)
    {
    tableId=id;
    }
    else
    {
        QString errMsg=QString("GeneralPurposeTable::setTableId==>Received negative Id.Exiting");
        emit logMessage(errMsg);

       // showFatalErrorMessage(QString("Error at GeneralPurposeTable::setTableId"),errMsg);
        exit(0);
    }
}


/////////////////////////
/// \brief GeneralPurposeTable::setCellData ==> This is the public slot via which cell data is set into cell
/// \param row  Row number
/// \param col  Column number
/// \param val  Value which is to be displayed in cell
/// \return true==>Success in writing data in table cell , to be treated as ok , false==>Failure in writing data in table cell , returning false , to be treated as not ok
///


bool GeneralPurposeTable::setCellData(int row, int col, QVariant val){

    ///

    if(validateRowNumber(row) && validateColumnNumber(col))
    {
        QList< QTableWidgetItem *> rowItems=cellItems.at(row);
        QTableWidgetItem *item = rowItems.at(col);


        item->setData(Qt::DisplayRole,val);


        return true; ///
    }
    else
    {
        emit logMessage(QString("GeneralPurposeTable::setCellData==>Invalid Row or Column Number.Ignoring Cell font Color Change Request "));
        return false; ///
    }
}





bool GeneralPurposeTable::setCellButton(int r, int c, QWidget *w ){

    if(validateRowNumber(r) && validateColumnNumber(c))
    {
      setCellWidget(r,c,w);
      return true;/// Success in putting button in the cell , returning true , to be treated as ok
    }
    else {
        emit logMessage(QString("GeneralPurposeTable::setCellButton==>Invalid Row or Column Number.Ignoring Cell font Color Change Request "));
        return false; /// Failure in putting button in the cell  , returning false , to be treated as not ok
    }
}



/** @brief Create the rows, columns and cells. */
void GeneralPurposeTable::createTable()
{
    setRowCount(rowNum) ;
    setColumnCount(colNum);
    alternateRowColorFlag=true;

    setAlternatingRowColors(alternateRowColorFlag);
    createCellItems();

}




/** @brief Set the column headers (one per column). */
void GeneralPurposeTable::setHorizontalHeader(QStringList l)
{


     if(l.size()==colNum)/// List size mus be equal to column number
     {
         setHorizontalHeaderLabels(l);
         QHeaderView* headerView = new QHeaderView(Qt::Horizontal);

         headerView->setFont(defaultHeaderFont);

     }
     else
     {
         emit logMessage(QString("GeneralPurposeTable::setHorizontalHeader==>Size of QStringList is not matching with Colum Number .Ignoring..  "));
     }



}



/** @brief The default cell decoration. */
void GeneralPurposeTable::loadDefaultValues()
{

/// These are the default decorative parameters of each cell.
/// By default all the cell will use these values.

 int val=3;
 if(val==1)
 {
    defaultTextAlignment=Qt::AlignLeft;
 }
 else if(val==2)
 {
   defaultTextAlignment=Qt::AlignRight;
 }
 else if(val==3)
 {
   defaultTextAlignment=Qt::AlignCenter;
 }
 else
 {
     defaultTextAlignment=Qt::AlignCenter;
 }


 //gs->getDefaultSettings(QString("#")%QString("DEFAULT_CELL_TEXT_COLOR"));

 //defaultTextColor=QColor(0,0,255,255);
 defaultTextColor=QColor(QString("blue"));

 defaultCellFontFamilyName=QString("Times");//QString("Times");
 defaultCellFontSize=12;//12;



 defaultHeaderFontFamilyName=QString("Times");
 defaultHeaderFontSize=12;


 defaultCellFont = QFont(defaultCellFontFamilyName, defaultCellFontSize, QFont::Bold);
 defaultHeaderFont= QFont(defaultHeaderFontFamilyName, defaultHeaderFontSize, QFont::Bold);

 defaultTooltipText=QString("");

 emit logMessage(QString("GeneralPurposeTable::loadDefaultValues() complete.Leaving"));


}

/** @brief Read the table settings (INI_FILE_PATH). */
void GeneralPurposeTable::loadSettings()
{
    QByteArray value = qgetenv("INI_FILE_PATH");
    QString iniFilePath=value.constData();
    QSettings settings(QString("%1/%2").arg(iniFilePath).arg(QString("Settings.ini")), QSettings::IniFormat);

//FONT_ALIGNMENT=AlignCentre





    if(!settings.value("FONT_ALIGNMENT").toString().isEmpty() )
    {
       QString fontAlignmentText=settings.value("FONT_ALIGNMENT").toString();

       if(fontAlignmentText==QString("AlignLeft"))
       {
           defaultTextAlignment=Qt::AlignLeft;
       }
       else if(fontAlignmentText==QString("AlignRight"))
       {
           defaultTextAlignment=Qt::AlignRight;
       }
       else
       {
           defaultTextAlignment=Qt::AlignCenter;
       }


    }


             if(!settings.value("FONT_COLOR").toString().isEmpty() )
               {
                     textColor=QColor(settings.value("FONT_COLOR").toString());
               }

             if(!settings.value("FONT_FAMILY").toString().isEmpty() )
              {
                     cellFontFamilyName=settings.value("FONT_COLOR").toString();
              }

            if(settings.value("FONT_SIZE").toInt()>0 )
             {
                     cellFontSize=settings.value("FONT_SIZE").toInt();
             }

            QString fontWeight=settings.value("FONT_WEIGHT").toString();

            if(fontWeight.toUpper()==QString("NORMAL"))
            {
                cellFont = QFont(cellFontFamilyName, cellFontSize, QFont::Normal);
            }
            else
            {
                 cellFont = QFont(cellFontFamilyName, cellFontSize, QFont::Bold);
            }





}

/** @brief Create every cell item. */
void GeneralPurposeTable::createCellItems()
{
    for(int rcount=0;rcount<rowNum;++rcount)
      {

         QList< QTableWidgetItem *> rowItems;

        for(int ccount=0;ccount<colNum;++ccount)
           {

              QTableWidgetItem *item = new QTableWidgetItem;

              item->setFlags(Qt::NoItemFlags); // this will make cell un editable

              item->setTextAlignment(defaultTextAlignment);

              item->setTextColor(textColor );//defaultTextColor

              item->setFont(cellFont);//QFont("Times", 12, QFont::Bold)

              item->setToolTip(QString("This is a tool tip at cell num %1 %2").arg(rcount).arg(ccount));

              item->setData(Qt::DisplayRole,QString(""));

              setItem(rcount,ccount, item);

              rowItems<<item;
        }

        cellItems<<rowItems;
    }

    emit logMessage(QString("GeneralPurposeTable::createCellItems() Creation of Cell items are complete.Leaving."));

}


/** @brief Set the text colour of cell (`r`, `c`). */
void GeneralPurposeTable::setCellFontColor(int r,int c,QColor cl)
{

    if(validateRowNumber(r) && validateColumnNumber(c))
    {
     QList< QTableWidgetItem *> rowItems =cellItems.at(r);
     rowItems.at(c)->setTextColor(cl);
    }
    else
    {
        emit logMessage(QString("GeneralPurposeTable::setCellFontColor==>Invalid Row or Column Number.Ignoring Cell font Color Change Request "));
    }
}

/** @brief Set the text colour of cell `location`. */
void GeneralPurposeTable::setCellFontColor(QPair<int,int> location,QColor cl)
{
    /// This is a public method used to change the font color of a cell.
    /// Input is the co ordinate in QPair<int,int>. First is row and second is column


    if(validateRowNumber(location.first) && validateColumnNumber(location.second))
     {
            // Row and column entry is validated

            setCellFontColor(location.first,location.second,cl);
     }
    else
     {

     }
}




/** @brief Set the font of cell (`r`, `c`). */
void GeneralPurposeTable::setCellFont(int r,int c,QFont fn){

    if(validateRowNumber(r) && validateColumnNumber(c))
     {
         QList< QTableWidgetItem *> rowItems =cellItems.at(r);// Fetching QTableWidgetItem pointer list for row r
         rowItems.at(c)->setFont(fn);// Fetching entry for column c and applying font.
     }
    else
    {
         emit logMessage(QString("GeneralPurposeTable::setCellFont==>Invalid Row or Column Number.Ignoring Cell font Change Request "));
    }

}

void GeneralPurposeTable::setCellBackgroundColor(int r,int c,QColor bgColor)
{

    if(validateRowNumber(r) && validateColumnNumber(c))
    {
     QList< QTableWidgetItem *> rowItems =cellItems.at(r);
     rowItems.at(c)->setBackgroundColor(bgColor);
    }
    else
    {
        emit logMessage(QString("GeneralPurposeTable::setCellBackgroundColor==>Invalid Row or Column Number.Ignoring Cell background color Change Request "));
    }

}


/** @brief Set the tooltip of cell (`r`, `c`). */
void GeneralPurposeTable::setCellTooltip(int r,int c,const QString & tp)
{
    if(validateRowNumber(r) && validateColumnNumber(c))
    {
     QList< QTableWidgetItem *> rowItems =cellItems.at(r); // Fetching Cell items
     rowItems.at(c)->setToolTip(tp);// Setting Tooltip to that item
    }
    else
    {
        emit logMessage(QString("GeneralPurposeTable::setCellBackgroundColor==>Invalid Row or Column Number.Ignoring Cell background color Change Request "));
    }
}



/** @brief True for a valid row. */
bool GeneralPurposeTable::validateRowNumber(int rNum)
{
    if(rNum>=0 && rNum<rowNum)
    {
        return true;
    }
    else return false;
}

/** @brief True for a valid column. */
bool GeneralPurposeTable::validateColumnNumber(int cNum)
{
    if(cNum>=0 && cNum<colNum)
    {
        return true;
    }
    else return false;
}
