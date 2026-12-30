/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PRECISECONTROL_H
#define PRECISECONTROL_H

#include <QWidget>
#include<QPushButton>
#include<QTimer>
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
