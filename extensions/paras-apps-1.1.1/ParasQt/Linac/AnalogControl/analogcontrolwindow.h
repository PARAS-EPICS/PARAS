/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef ANALOGCONTROLWINDOW_H
#define ANALOGCONTROLWINDOW_H

#include <QWidget>
#include<QStackedWidget>
#include<SelectionBar/selectionbar.h>
#include<AnalogControl/analogcontrolwidget.h>
#include <QKeyEvent>
#include <QPaintEvent>
class AnalogControlWindow : public QWidget
{
    Q_OBJECT
public:
   //explicit AnalogControlWindow(QWidget *parent = 0);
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
