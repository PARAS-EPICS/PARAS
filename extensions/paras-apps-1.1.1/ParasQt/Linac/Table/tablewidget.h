/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file tablewidget.h
 * @brief TableWidget: the paged parameter table (a spin box selects the page).
 *
 * The pages and their rows come from the table database,
 * TABLE_ENTRY_DATABASE_FILE_NAME or \<ini path>/Database/TableDataBase.ini.
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef TABLEWIDGET_H
#define TABLEWIDGET_H

#include <QWidget>
#include<QSpinBox>
#include<QStackedWidget>
#include<QSettings>
#include<Table/tableinterface.h>
#include <QPaintEvent>
/** @brief The paged PV table of the console. */
class TableWidget : public QWidget
{
    Q_OBJECT
public:
    explicit TableWidget(QWidget *parent = 0);
    void setupPage(int num);
    void setupPages();
    int pageCount() const;               ///< tables (pages) read from the table database
    QString pageTitle(int page) const;   ///< TABLE_\<page>_NAME, empty if none

signals:
    void pageChanged(int page);          ///< the page shown changed (onSpinboxValueChange)

public slots:
   void onSpinboxValueChange(int num);
private slots:

private:

static const int COL0=0;
static const int COL1=1;
static const int COL2=2;
static const int COL3=3;
static const int COL4=4;
static const int COL5=5;
static const int COL6=6;
static const int COL7=7;
static const int COL8=8;
static const int COL9=9;
static const int COL10=10;
static const int COL11=11;


QSpinBox *sb;
QLabel *pageName;
QList<TableInterface *> tableList;
QStackedWidget *stackedWidget ;

void paintEvent(QPaintEvent *);

void readSettings();//Private Method:1
void readTableDatabase();//Private Method:2
void readTableDatabase_Updated();//Private Method:2.1
void initialize();//Private Method:3
void createStackedWidget();//Private Method:4
void setupGUI();//Private Method:5
void SetBgImage(QWidget *pButton);
QSettings *settings1;

int numberOfTable;
QString fileNameTableDatabase;
int numberOfRows,numberOfColumns;
QString tableBorderColorString;




QStringList tableName;
QString BLANK;

QList<QStringList> pvKeys;

QHash<int,QList<QStringList> > tablePvKeys;

QMap<QString,QString> customTooltips;
};

#endif // TABLEWIDGET_H
