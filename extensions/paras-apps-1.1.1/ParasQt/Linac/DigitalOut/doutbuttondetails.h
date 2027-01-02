/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file doutbuttondetails.h
 * @brief DoutButtonDetails: a singleton holding each digital output's settings
 *        from "Do Channel Settings.csv", looked up by PV name.
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef DOUTBUTTONDETAILS_H
#define DOUTBUTTONDETAILS_H

#include <QObject>
#include<QMap>
/**
 * @brief The configured details of each digital output button (type, colours,
 *        images).
 */
class DoutButtonDetails : public QObject
{
    Q_OBJECT
public:

     static DoutButtonDetails * getInstance();
    ~DoutButtonDetails();


    static const int TOTAL_FIELD_COUNT=8;



    /** @brief Field positions in a configuration line. */
    enum Location{PARAMETER_NAME_LOCATION=0,PV_KEY_LOCATION,BUTTON_TYPE_LOCATION,FUNCTIONAL_TYPE_LOCATION,
          HIGH_TEXT_COLOR_LOCATION,LOW_TEXT_COLOR_LOCATION,HIGH_IMAGE_LOCATION,LOW_IMAGE_LOCATION};


    QString getDoutButtonParameter(const QString & pvnm,int parameter);

signals:

public slots:


private:

QString fileName;
void readConfigFile();
bool checkPvName(const QString & nm);
QMap<QString,QStringList> pvPropertiesMap;

/// Singleton Related Declaration

explicit DoutButtonDetails(QObject *parent = 0);

DoutButtonDetails(const DoutButtonDetails&);
DoutButtonDetails & operator=(const DoutButtonDetails&);
static bool instance_exists;
static DoutButtonDetails* _theOnlyInstance;


/// end of Singleton Related Declaration

};

#endif // DOUTBUTTONDETAILS_H
