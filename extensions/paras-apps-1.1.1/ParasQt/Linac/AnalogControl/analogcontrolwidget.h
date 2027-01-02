/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file analogcontrolwidget.h
 * @brief AnalogControlWidget: the control for one analog parameter, built from
 *        a ParasAnalogSlider (setpoint), an AnalogProcessValueViewer
 *        (readback), a RateSelector and ContinousButtonsGroupBox (continuous
 *        up/down at the chosen rate) and PreciseControl (fine steps from the
 *        keyboard).
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef ANALOGCONTROLWIDGET_H
#define ANALOGCONTROLWIDGET_H

#include <QWidget>
#include<ParasAnalogSlider.h>   // was QEAnalogSlider (QEFramework)
#include<analogprocessvalueviewer.h>
#include<AnalogControl/rateselector.h>
#include<AnalogControl/continousbuttonsgroupbox.h>
#include<pvmonitor.h>
#include<pvmonitorfactory.h>
#include<SelectionBar/selectionbar.h>
#include<AnalogControl/precisecontrol.h>
#include <QKeyEvent>
/** @brief The control of one analog parameter. */
class AnalogControlWidget : public QWidget
{
    Q_OBJECT
public:
    explicit AnalogControlWidget(int ,QWidget *parent = 0);
    void setAnalogOutControlSignalPvName(const QString & csPvnm);
    void setAnalogOutReadbackSignalPvName(const QString & rbPvnm);
    void setAnalogOutProcessPvName(const QString & prPvnm);
    void setAnalogOutProcessName(const QString & prNm);
    void setStepSize(double stSize);
    void setMajorInterval(double);
    void setMinorInterval(double);

    void setEnabled(bool state);
    /** @brief Press Stop. */
    void clickStopButton() { contControl->clickButton(ContinousButtonsGroupBox::BUTTON_CONT_STOP); }

    /** @brief The process value text. */
    QString getProcessValue(){return apvw->getProcessValue();}

signals:
    void processValueReady(const QString &);
    void processValueChanged();
    void scanCode(int);
public slots:
  void incrementSliderValue(int n=1);
  void decrementSliderValue();
  void changeSliderValue(int type,double changeAmount);
  void setTimeInterval(int state);

void acceptKeyPressEvent(QKeyEvent *keyEvent );
void acceptKeyReleaseEvent(QKeyEvent *keyEvent );

private slots:

  void onRateChange(int mode);

private:
    /** @brief DRVL..DRVH, or LOPR..HOPR without a drive range */
    void driveRange(double& lower, double& upper);

    static const int INCREMENT=0;
    static const int DECREMENT=1;

    int selfId;
    ParasAnalogSlider * sl;
    AnalogProcessValueViewer *apvw;
    QString variablePropertyName,readbackPropertyName; /// This is the pv for analog out and its readback signal
    QString processName;// This is not pv , but the comprehensive description of process such as Solinoid Current
    QString processPropertyName;// This is the pv for analog out after conversion


   // SelectionBar *sbar;

    RateSelector *rs;
    ContinousButtonsGroupBox *contControl;

    PreciseControl *pc;

    PvMonitor *pvm;
    PvMonitorFactory *pvmFactory;

    double stepSize,majorIntervalSize,minorintervalSize;
    double baseStepSize;

    //void paintEvent(QPaintEvent *);
    //bool eventFilter(QObject *, QEvent *event);
};

#endif // ANALOGCONTROLWIDGET_H
