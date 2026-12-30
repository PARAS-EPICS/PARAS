/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef DIGITALINWIDGET_H
#define DIGITALINWIDGET_H

#include <QWidget>
#include<QLabel>
#include<pvmonitor.h>
class DigitalInWidget : public QWidget
{
    Q_OBJECT
public:
    explicit DigitalInWidget(int count,const QStringList & pvnmList,QWidget *parent = 0);

signals:

public slots:

private slots:
    void updateData(QString, QString nm);

private:
    QLabel *displayLabel;
    QString dataString;
    int pvCount;
    QStringList diPvNameList;
    QList<PvMonitor *> pvMonitorList;

};

#endif // DIGITALINWIDGET_H
