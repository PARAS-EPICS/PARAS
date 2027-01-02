/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file doutbuttonfactory.h
 * @brief DoutButtonFactory: one DigitalOutButton per PV for the program (a
 *        singleton), so tables that show the same output share one button.
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef DOUTBUTTONFACTORY_H
#define DOUTBUTTONFACTORY_H

#include <QObject>
#include<QMap>
/** @brief Creates the configured output widget for a PV. */
class DoutButtonFactory : public QObject
{
    Q_OBJECT
public:
    static DoutButtonFactory* getInstance();
    QWidget * getDoutButton(const QString & pvnm);
    ~DoutButtonFactory();
signals:

public slots:


private:

QMap<QString,QWidget *> doutButtonsMap;

void readConfigFile();
bool checkPvName(const QString & nm);
QMap<QString,QStringList> pvPropertiesMap;

/// Singleton Related Declaration

explicit DoutButtonFactory(QObject *parent = 0);

DoutButtonFactory(const DoutButtonFactory&);
DoutButtonFactory & operator=(const DoutButtonFactory&);
static bool instance_exists;
static DoutButtonFactory* _theOnlyInstance;


/// end of Singleton Related Declaration

};

#endif // DOUTBUTTONFACTORY_H
