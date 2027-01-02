/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file analogcontrol.h
 * @brief AnalogControl: an empty base kept from the original GUI (its drawing
 *        code is commented out).
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef ANALOGCONTROL_H
#define ANALOGCONTROL_H

#include <QWidget>
#include<QList>
#include<QGroupBox>
#include<QList>
#include<QStringList>
#include<analogparameterviewer.h>
#include<analogprocessvalueviewer.h>
#include<QPainter>
#include<QPen>
/**
 * @brief Base widget of the analog control classes (no behaviour of its own).
 */
class AnalogControl : public QWidget
{
    Q_OBJECT
public:
    explicit AnalogControl(QWidget *parent = 0);

signals:

public slots:
//void setSignalValue(double val);
private:

   /** @brief QList\<AnalogParameterViewer *> apvList; */
    QList<AnalogProcessValueViewer *> apvList;
   /** @brief void loadSettings(); */
    QList<double> parameterConvFactor;
    QStringList parameterNameList,parameterUnitList,parameterVariableNamePropertyList;
    //void paintEvent(QPaintEvent *);
};

#endif // ANALOGCONTROL_H
