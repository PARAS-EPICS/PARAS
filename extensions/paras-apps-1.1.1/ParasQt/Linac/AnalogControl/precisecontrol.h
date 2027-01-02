/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file precisecontrol.h
 * @brief PreciseControl: the <=> button for fine adjustment with the keyboard
 *        (shortcut R, auto-repeat); receives key scan codes from its window.
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef PRECISECONTROL_H
#define PRECISECONTROL_H

#include <QWidget>
#include<QPushButton>
#include<QTimer>
/** @brief The <=> fine-step button. */
class PreciseControl : public QWidget
{
    Q_OBJECT
public:
    explicit PreciseControl(int ,QWidget *parent = 0);
    void setButtonTextColor(int,int,int);

signals:
void rightMouseClicked();
void rightMousePressed();
void leftMousePressed();

void rightMouseReleased();
void leftMouseReleased();

void pressed();
void released();

public slots:
void receiveTimeIntervalMode(int mode);
void receiveScanCode(int num);
private slots:
//void onClicked(bool);
//void onClickedRightBtn();


void onRightMousePressed();
void onLeftMousePressed();
void onRightMouseReleased();
void onLeftMouseReleased();


void onTimerTimeout();






bool eventFilter(QObject *, QEvent *event);

private:
int btnId;
int fontSize,fontWeight;
QFont font;
QPushButton *pb;

QString DEFAULT_STYLE_SHEET;

QTimer *rightBtnTimer;
int timeInterval;

};

#endif // PRECISECONTROL_H
