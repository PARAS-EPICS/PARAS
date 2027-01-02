/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file tableinterface.h
 * @brief TableInterface: one page of the parameter table: rows of name, PV
 *        values and digital output buttons, sized and coloured from
 *        Settings.ini (NUMBER_OF_ROWS, NUMBER_OF_COLUMNS, TABLE_COLUMN_NAMES,
 *        ROW_COLOR).
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef TABLEINTERFACE_H
#define TABLEINTERFACE_H

#include <QWidget>
#include<QSpinBox>
#include<QTimer>
#include<QLabel>
//#include<QFileInfo>
#include<Table/generalpurposetable.h>
//#include<Doutbutton/doutbutton.h>
#include<QByteArray>
#include<QErrorMessage>
#include<QPair>


#include<DigitalOut/digitalout.h>
#include<DigitalOut/digitaloutbutton.h>
#include <QPaintEvent>
/**
 * @brief One page of the PV table: names, analog and digital columns and output
 *        buttons.
 */
class TableInterface : public QWidget
{
    Q_OBJECT
public:
    explicit TableInterface(int ID,QWidget *parent = 0);
    ~TableInterface();
signals:

void commandWriteStatus(bool,QByteArray);/// First aargument true=suceess, false=failure,second argument = incoming command
void commandToServer(QByteArray command);
void responseFromModbus(QByteArray);
void error(QString);
void logMessage(const QString &);
public slots:

    /** @brief void setTableAlternateRowColor(QColor); */
    void setCellWidget(int r,int c, QWidget * w);
    void setCellData(int r , int c, QVariant val);
    void setSize(int,int);
    //void setConnectionStatus(bool status,QString message);

    void hideDoutButtons();
    void setId(int);
    void setVisibility(bool);
    void updateTableCells();


   // void refreshFromDiDataList(const QStringList & );
   // void refreshFromAiDataList(const QStringList & );
   // void refreshFromAoDataList(const QStringList &);

    void onSpinBoxValueChange(int val);

    void setDoutMonitorPv(int row,int col,QString pvnm);

    void setDiMonitorPv(int row,int col,QString pvnm);
    /** @brief void setAiMonitorPv(int row,int col,QString pvnm); */
    void setAnalogParameterMonitorPv(int row,int col,QString pvnm);
    void updateDi(QString data,QString pvn);
    void updateAi(QString, QString pvn);

    void setTooltipString(int rowNum, int colNum, const QString & txt);


    //void serverSynchronization();
protected:
    void paintEvent(QPaintEvent *);

private slots:

 /** @brief void processModbusResponse(QByteArray ); */
    void onConnectionChanged(QString pvn, bool);

private:

void setupNameColumn();
void setupAiColumns();
void setupAoColumns();
void setupDiColumns();
//void setupDoButtons();


void setFonts();
bool aofontColorsSet;
int  callCount;

/** @brief Column numbers. */
enum{NAME_COLUMN=0,
     AO_0_COLUMN,
     AO_1_COLUMN,
     AI_0_COLUMN,
     AI_1_COLUMN,
     AI_2_COLUMN,
     DI_0_COLUMN,
     DI_1_COLUMN,
     DI_2_COLUMN,

    };



static const int DEFAULT_PRECISION=2;

static const int AI_PER_ROW=3;
static const int AO_PER_ROW=2;

static const int DI_PER_ROW=3;

static const int DOUT0LOCATION=0;/// It is the location of the dout0 index in the list instrumentInfo->getDoutIndexes(instrumentIndex);
static const int DOUT1LOCATION=1;/// It is the location of the dout0 index in the list instrumentInfo->getDoutIndexes(instrumentIndex);
static const int DOUT2LOCATION=2;/// It is the location of the dout0 index in the list instrumentInfo->getDoutIndexes(instrumentIndex);


static const int dout1Location=1;/// It is the location of the dout1 index in the list instrumentInfo->getDoutIndexes(instrumentIndex);
static const int dout2Location=2;/// It is the location of the dout2 index in the list instrumentInfo->getDoutIndexes(instrumentIndex);


QErrorMessage errMsg;
QStringList creationLog;

 // static const unsigned int DOOUT_0_COL=9;


    int id;
    bool isVisible;
    QString ssString;

    int numberOfRows,numberOfColumns;
    GeneralPurposeTable *table;
    void createTable();
    /** @brief QSpinBox *spinbox; */
    int rowNum;
    int colNum;

    int singleColWidth;
    int singleRowHeight;

    int numberOfTables;

    QStringList horHeaderLabel;

    QList<DigitalOut *> buttonListDOut0;/// This list holds the pointer of DoutButton used in Dout0 Column
    QList<DigitalOut *> buttonListDOut1;/// This list holds the pointer of DoutButton used in Dout0 Column
    QList<DigitalOut *> buttonListDOut2;/// This list holds the pointer of DoutButton used in Dout0 Column

  //  QList<DigitalOutButton *> buttonListDOut0;/// This list holds the pointer of DoutButton used in Dout0 Column
  //  QList<DigitalOutButton *> buttonListDOut1;/// This list holds the pointer of DoutButton used in Dout0 Column
  //  QList<DigitalOutButton *> buttonListDOut2;/// This list holds the pointer of DoutButton used in Dout0 Column


    void createDoutButtons();

    int DOUT_0_COL,DOUT_1_COL,DOUT_2_COL;

    int numOfButtonsPerRow;

    int numOfButtons;



    static const int DEFAULT_ALTERNATE_ROW_COLOR_RED=150;
    static const int DEFAULT_ALTERNATE_ROW_COLOR_GREEN=120;
    static const int DEFAULT_ALTERNATE_ROW_COLOR_BLUE=150;

     QStringList horHeaderLabels,defaultHorHeaderLabels;

    int alternateRowColorRed,alternateRowColorGreen,alternateRowColorBlue;

    QString rowColorString,alternateRowColorString;
    QString doutButtonZeroStateTextColor,doutButtonOneStateTextColor;

    int refreshTime;
    void defaultParameterValues();
    void loadSettings();



    QTimer *selfTimer;
    //QFileInfo fi;
    //QString iniFileChangeTime;

    QMap<QString,QString> cellMap;
    QMap<QString,QString> cellUnit;


    QMap<QString,int> cellAoIndexMap;
    QMap<QString,int> cellAiIndexMap;
    QMap<QString,int> cellDiIndexMap;


  /** @brief GlobalSettings *gs; */
    QString blankString,blankSpace;

//InstrumentInfoInterface *instrumentInfo;

QList<int> instrumentIndexList;/// Index position is row number , value is the instrument index.

QList<int> aiIndexes,aoIndexes,diIndexes,do0Indexes;


//AnalogInInfo *aiInfo;
//AnalogOutInfo *aoutInfo;
//DigitalInInfo *dinInfo;
//DigitalOutInfo *doInfo;

/// Key is the ai or ao parameter index , value is corresponding unit.
QMap<int,QString> aiIndexToUnitMap,aoIndexToUnitMap;

QMap<QString,QString> tooltipString;

 //QPair<int , int> coOrdinates;


 QHash<QString,PvMonitor * > diNameHash;

 QHash<QString,QList< QPair<int , int> > > diCoordinateHash1;

 QHash<QString,PvMonitor * > aiNameHash;


 QHash<QString,QList< QPair<int , int> > > aiCoordinateHash1;

 QList<PvMonitor *> allPvList;


 QHash<QString,QList< QPair<int , int> > > totalCoordinateHash;
 QHash<QString,PvMonitor * > totalNameHash;
//GlobalMessageLogger *mesgLogger;
//void createMessageLogger();

 QString roundedValue(float val, int prec=DEFAULT_PRECISION);
};

#endif // TABLEINTERFACE_H
