/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file generalpurposetable.h
 * @brief GeneralPurposeTable: a QTableWidget with the console's fonts and
 *        colours (FONT_* keys of Settings.ini).
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef GENERALPURPOSETABLE_H
#define GENERALPURPOSETABLE_H

#include <QTableWidget>
#include<QRadioButton>
#include<QColor>
#include<DigitalOut/digitalout.h>
#include <QTableWidgetItem>
/** @brief #include\<globalmessagelogger.h> #include\<globalsettings.h> */
class GeneralPurposeTable : public QTableWidget
{
    Q_OBJECT
public:
    explicit GeneralPurposeTable(QWidget *parent = 0);
    explicit GeneralPurposeTable(int rw,int cl , QWidget *parent = 0);
    ~GeneralPurposeTable();
signals:
    void errorMessage(QString);
    void logMessage(const QString &);
public slots:

    /// In case of mutiple tables , tableId holds the id of table which is presently visible.
    /// This is set via public slot void setTableId( int id );
    void setTableId( int id );

    /// Via this public slot data is put in the table. If success reuns true
    /// Arguments are int row,int col , QVariant Val
    bool setCellData(int , int , QVariant );

    /// Via this public slot QRadiobutton is placed on the table cell. If success reuns true
     /// Arguments are int row,int col , QRadioButton * rb
    bool setCellButton(int ,int , QWidget * );

    void setHorizontalHeader(QStringList);

    /** @brief void setCellFontSize(int r , int c , int fontSize ); */
    void setCellBackgroundColor(int r,int c,QColor bgColor);

    void setCellFontColor(int /*r*/,int /*c*/,QColor /*cl*/);
    void setCellFontColor(QPair<int,int> /*location*/,QColor /*cl*/);
    void setCellFont(int /*r*/,int /*c*/,QFont /*fn*/);
    void setCellTooltip(int r,int c,const QString & tp);

private:


    static const int DEFAULT_TABLLE_ID=0;
    static const int DEFAULT_ROW_COUNT=10;
    static const int DEFAULT_COL_COUNT=5;



    /// In case of mutiple tables , tableId holds the id of table which is presently visible.
    /// This is set via public slot void setTableId( int id );

    int tableId;



    int rowNum,colNum;

    /** @brief GeneralPurposeTable *table; */
    QList< QList<QTableWidgetItem *>  > cellItems;


   void loadDefaultValues();/// This is called to load the default values.
   void loadSettings();
   int defaultTextAlignment;/// This will hold the default alignment detail for ALL cells
   QColor defaultTextColor,textColor; /// This will hold the default text Color for ALL cells
   QString defaultTooltipText;
   QString defaultCellFontFamilyName,defaultHeaderFontFamilyName,cellFontFamilyName;
   int defaultCellFontSize,defaultHeaderFontSize,cellFontSize;
   QFont defaultCellFont,defaultHeaderFont,cellFont;



   bool alternateRowColorFlag;
   void createTable();








    void createCellItems();




    bool validateRowNumber(int rNum) ;/// This checks the validity of row number
    bool validateColumnNumber(int cNum);/// This checks the validity of col number


    //GlobalMessageLogger *mesgLogger;
   // void createMessageLogger();

   // GlobalSettings *gs;
};

#endif // GENERALPURPOSETABLE_H
