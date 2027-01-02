/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file analogcontrolwindow.h
 * @brief AnalogControlWindow: one slot of the analog panel: a selection bar to
 *        choose which parameter it controls (from the channel list), and the
 *        AnalogControlWidget for it.
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef ANALOGCONTROLWINDOW_H
#define ANALOGCONTROLWINDOW_H

#include <QWidget>
#include<QStackedWidget>
#include<SelectionBar/selectionbar.h>
#include<AnalogControl/analogcontrolwidget.h>
#include <QKeyEvent>
#include <QPaintEvent>
/**
 * @brief A window with a parameter selection bar and the control of the
 *        selected parameter.
 */
class AnalogControlWindow : public QWidget
{
    Q_OBJECT
public:
   /** @brief explicit AnalogControlWindow(QWidget *parent = 0); */
    explicit AnalogControlWindow( int id,
                                 const QStringList & nmList,
                                 const QStringList & procPvKeyList,
                                 const QStringList & sigPvKeyList,
                                 const QList<double> & stepSizeList,
                                 const QList<double> & majorIntervalList,
                                 const QList<double> & minorintervalList,
                                 QWidget *parent = 0);
    void setUpKeyCode(int);
    void setDownKeyCode(int);

signals:
 void keyPress(QKeyEvent *);
 void keyRelease(QKeyEvent *);
 void upKeyPress();
 void downKeyPress();
 void scanCode(int);
public slots:
void onSelectionChange(int, QString parameter);
void onReleaseClick();

private slots:
void setProcessValue();

protected:
void paintEvent(QPaintEvent *) ;
bool eventFilter(QObject *, QEvent *event);

private:

 int selfId;
 int upkeyCode,downkeyCode;
 QString defaultBorderPenColorString;
 QStringList nameList, processPvKeyList,signalPvKeyList;
 QList<double> stepSizelist,majorIntervallist,minorintervallist;
 int lastIndex;

void createStackedWidget();
QStackedWidget *stackedWidget ;
QWidget *w;

SelectionBar *bar;

};

#endif // ANALOGCONTROLWINDOW_H
