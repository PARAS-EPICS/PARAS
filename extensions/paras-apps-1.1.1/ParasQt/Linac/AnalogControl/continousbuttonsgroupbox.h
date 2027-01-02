/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file continousbuttonsgroupbox.h
 * @brief ContinousButtonsGroupBox: << and >> buttons; while one is active a
 *        timer emits timeOutDown()/timeOutUp() at the selected rate until
 *        stopped.
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef CONTINOUSBUTTONSGROUPBOX_H
#define CONTINOUSBUTTONSGROUPBOX_H

#include <QGroupBox>
#include <QPushButton>
#include <QTimer>
class QPushButton;
class QTimer;
/** @brief Continuous up, stop and down buttons with a repeat timer. */
class ContinousButtonsGroupBox : public QWidget
{
    Q_OBJECT
    Q_ENUMS(MODE)
    Q_ENUMS(BUTTON_DESCRIPTION)

public:
    explicit ContinousButtonsGroupBox(QWidget *parent = 0);
    bool isTimerRunning() const ;
    void setTimeIntervalValues(int mode,int value);

/** @brief Continuous mode. */
typedef enum {MODE_DOWN=-1,MODE_STOP,MODE_UP} MODE;
/** @brief Button ids. */
typedef enum {BUTTON_CONT_DOWN=-11,BUTTON_CONT_STOP,BUTTON_CONT_UP} BUTTON_DESCRIPTION;
signals:
void timeOut(int mode);
void timeOutUp();
void timeOutDown();
void stopped();
/** @brief void errorMessage(QString); */
void logMessage(const QString&);

public slots:
    void setEnabledUpButton(bool);
    void setEnabledDownButton(bool);
    void receiveTimeIntervalMode(int);
    void setTimeInterval(int interval);

    void clickButton(int buttonType);


    void stopPbclicked();
    void continuousUpPbclicked();
    void continuousDownPbclicked();

private slots:



    void onTimerTimeout();
private:
    static const int ACTIVE_STATE_FONT_SIZE=12;
    static const int PASSIVE_STATE_FONT_SIZE=10;
    QString activeStateFontColor,passiveStateFontColor;

     int slowRateTimeInterval,mediumRateTimeInterval,fastRateTimeInterval;
    int presentMode;
    QPushButton *continuousUpPb,*continousDownPb,*stopPb; /// push buttons for continous up , down and stop

    QTimer *timer;
    int timeoutTime;
    void changeState();
    void changeLook(QPushButton *pb,bool state);
};

#endif // CONTINOUSBUTTONSGROUPBOX_H
