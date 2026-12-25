/* SPDX-License-Identifier: LicenseRef-PARAS */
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
class AnalogControl : public QWidget
{
    Q_OBJECT
public:
    explicit AnalogControl(QWidget *parent = 0);

signals:

public slots:
//void setSignalValue(double val);
private:

   // QList<AnalogParameterViewer *> apvList;
    QList<AnalogProcessValueViewer *> apvList;
   // void loadSettings();
    QList<double> parameterConvFactor;
    QStringList parameterNameList,parameterUnitList,parameterVariableNamePropertyList;
    //void paintEvent(QPaintEvent *);
};

#endif // ANALOGCONTROL_H
