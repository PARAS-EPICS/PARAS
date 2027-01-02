// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file mainwindow.cpp
 * @brief RFControl main window (mainwindow.h): sized to the screen, the table
 *        above the "Sliders" tab.
 */
#include "mainwindow.h"
#include "ui_mainwindow.h"
#include<Table/tableinterface.h>
#include<AnalogControl/analogcontrolpanel.h>
#include<settingsandconstants.h>
#include<QScreen>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QPushButton>
#include <QTabWidget>
#include <QRect>
#include <QSizePolicy>
#include <QDebug>
/** @brief The RFControl window: the analog control window and its panels. */
MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
{
    ui->setupUi(this);
    gatherScreenInfo();
    /// Was setFixedSize(full screen geometry): with the taskbar and title bar
    /// the bottom of the window (the second row of sliders) was off screen.
    /// main() shows the window maximized on the available area instead.
    resize(screenWidthInPixels,screenHeightInPixels);

    table=new TableWidget(this);
    //connect(pc,SIGNAL(valueChanged(int)),table,SLOT(onSpinboxValueChange(int)));
    table->onSpinboxValueChange(0);

  //     table = new QENTTable(this);

    /// Table_Widget_Width is obtained from the readSettings function and read from the config file.
  //  table->setFixedWidth(Table_Widget_Width); /// Table_Widget_Width is read from the config file in readSettings() function //1080
   QStringList pvList= QStringList()<<QString("AMPON")<<QString("LLRFON")<<QString("LLRFOFF");
//   table->setVerticalHeader(pvList);
   /// Was table->setFixedWidth(screenWidthInPixels*0.72), leaving room for
   /// two meter panels that are no longer in the layout: the table now
   /// takes the full width.
   table->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
 //  table->setVariableNameProperty(QString("pva://llrfTableBoard"));

   /// Bind the table cells to their PVs (commented out in the QE version,
   /// so its table showed only headers).
   table->setupPages();


    /// acp is analog control panel. All the analog parameters which is controllable
    /// by sending signal to device can be controlled from this panel.

    AnalogControlPanel *acp= new AnalogControlPanel(this);
    connect(this,SIGNAL(scanCode(int)),acp,SIGNAL(scanCode(int)));

    /// Analog_Control_Widget_Height is read frm the config file in readSettings() function

    acp->setFixedHeight(320);

    QHBoxLayout *hbTableMeter = new QHBoxLayout;
    /// Table and two meter panels are put horizontally
    hbTableMeter->addWidget(table);//ti
    //hbTableMeter->addWidget(meterPanel1);
   // hbTableMeter->addWidget(meterPanel2);
  //  hbTableMeter->addWidget(new QPushButton());

    QTabWidget *widget0=new QTabWidget(this);
    widget0->addTab(acp,QString("Sliders"));

    QString tabToolTip=QString("Analog Control Sliders");

    widget0->tabBar()->setTabToolTip(0,tabToolTip);
    /// In a seperate layout analog control is created inside a horizontal layout
    QHBoxLayout *hbAnalogcontrol = new QHBoxLayout;
    //hb2->addWidget(acp);//aoc

    hbAnalogcontrol->addWidget(widget0);//widget0
    QVBoxLayout *vb= new QVBoxLayout;
    vb->addLayout(hbTableMeter,1);      /// the table takes the height the sliders leave
    vb->addLayout(hbAnalogcontrol,0);
    QTabWidget *widget=new QTabWidget(this);

    QWidget *w1= new QWidget;
    w1->setLayout(vb);
    widget->addTab(w1,QString("lebt"));
    widget->setTabText(0,"Hello");


    setCentralWidget(widget);

}

/** @brief Frees the window. */
MainWindow::~MainWindow()
{
    delete ui;
}


/**
 * @brief Record the available screen size (without the taskbar) for the layout.
 */
void  MainWindow::gatherScreenInfo()
{
    QScreen *screen = QGuiApplication::primaryScreen();
    QRect  screenGeometry = screen->availableGeometry();   /// without the taskbar

    screenWidthInPixels= screenGeometry.width();
    screenHeightInPixels= screenGeometry.height();

    SettingsAndConstants *settings=SettingsAndConstants::getInstance();

    QString widthStr=QString("%1").arg(screenWidthInPixels);
    settings->setEnvironmentVariable("SCREEN_WIDTH",widthStr.toLocal8Bit().constData());

    QString heightStr=QString("%1").arg(screenHeightInPixels);
    settings->setEnvironmentVariable("SCREEN_HEIGHT",heightStr.toLocal8Bit().constData());

    //qDebug()<<"********************";
    //qDebug()<<"available Geometry===>"<<screen->availableGeometry();
    //qDebug()<<"available Height===>"<<height;
    //qDebug()<<"available Width===>"<<width;
    //qDebug()<<"available Virtual Size===>"<<screen->availableVirtualSize();
    //exit(0);
}
