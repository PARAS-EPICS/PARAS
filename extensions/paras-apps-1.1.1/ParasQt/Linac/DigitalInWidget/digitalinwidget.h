/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file digitalinwidget.h
 * @brief DigitalInWidget: a label showing the states of a few binary input PVs.
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef DIGITALINWIDGET_H
#define DIGITALINWIDGET_H

#include <QWidget>
#include<QLabel>
#include<pvmonitor.h>
/** @brief The states of a few digital input PVs. */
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
