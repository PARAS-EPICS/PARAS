/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file analogparameterviewer.h
 * @brief AnalogParameterViewer: a framed line "name  value  unit" for one analog
 * parameter.
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef ANALOGPARAMETERVIEWER_H
#define ANALOGPARAMETERVIEWER_H

#include <QWidget>
#include<QLabel>
#include<QDebug>
#include<QStringList>
#include <QPaintEvent>
/** @brief A parameter's name, value and unit in a frame. */
class AnalogParameterViewer : public QWidget
{
    Q_OBJECT
public:
    explicit AnalogParameterViewer(QWidget *parent = 0);

signals:

public slots:
    /** @brief Set the name shown. */
    void setParameterName(QString str) { parameterLabel->setText(str);}
    /** @brief Set the unit shown. */
    void setUnit(QString str) { unitLabel->setText(str);}
    /** @brief Show an integer value times the conversion factor. */
    void setValue(long val)
    {
        //double sig=str.toDouble();
        double processVal=val*convFactor;
        valueLabel->setText(QString("%1").arg(processVal));
    }

    /** @brief Show a value given as text. */
    void setValue(QString str)
    {
        QStringList sl;
        sl=str.split(" ");
       // qDebug()<<sl.at(1)<<sl.size();

        if(sl.size()>=2)
        {
         unitLabel->setText(sl.at(sl.size()-1));
        }


        double sig=sl.at(0).toDouble();//str.toDouble();
        double processVal=sig*convFactor;
        valueLabel->setText(QString("%1").arg(processVal));
    }
    /** @brief Set the factor the value is multiplied by. */
    void setConversionFactor(double factor)
    {
        convFactor=factor;
        setToolTip(QString("Conversion Factor=%1").arg(convFactor));
    }
private:
QLabel *parameterLabel,*valueLabel,*unitLabel;
double convFactor;

void paintEvent(QPaintEvent *);
};

#endif // ANALOGPARAMETERVIEWER_H
