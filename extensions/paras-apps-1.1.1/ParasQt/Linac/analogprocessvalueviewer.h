/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef ANALOGPROCESSVALUEVIEWER_H
#define ANALOGPROCESSVALUEVIEWER_H

#include <QWidget>
#include<QLabel>
#include<pvmonitorfactory.h>
#include<pvmonitor.h>
class AnalogProcessValueViewer : public QWidget
{
    Q_OBJECT
public:
    explicit AnalogProcessValueViewer(QWidget *parent = 0);
    void setProcessParameterPV(const QString pvnm);
    void setProcessParameterName(const QString prnm) const {name->setText(prnm);}
    QString  getProcessValue(){return valueString;}
signals:
    void processValueReady(const QString &);
public slots:

private slots:
   void refreshProcessValue(QString, QString);
private:

    QLabel *name,*value;
    QString valueString;

    PvMonitorFactory *pvMonitorFactoryInstance;
    PvMonitor *pvm;

};

#endif // ANALOGPROCESSVALUEVIEWER_H
