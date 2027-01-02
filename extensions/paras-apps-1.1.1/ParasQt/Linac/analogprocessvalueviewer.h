/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file analogprocessvalueviewer.h
 * @brief AnalogProcessValueViewer: name and current value (with units) of a
 *        process PV, shown beside an analog control.
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef ANALOGPROCESSVALUEVIEWER_H
#define ANALOGPROCESSVALUEVIEWER_H

#include <QWidget>
#include<QLabel>
#include<pvmonitorfactory.h>
#include<pvmonitor.h>
/** @brief A process value (name, value and unit) under a slider. */
class AnalogProcessValueViewer : public QWidget
{
    Q_OBJECT
public:
    explicit AnalogProcessValueViewer(QWidget *parent = 0);
    void setProcessParameterPV(const QString pvnm);
    /** @brief Set the name shown. */
    void setProcessParameterName(const QString prnm) const {name->setText(prnm);}
    /** @brief The value text shown. */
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
