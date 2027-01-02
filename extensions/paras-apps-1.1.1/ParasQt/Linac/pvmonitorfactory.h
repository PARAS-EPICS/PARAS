/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file pvmonitorfactory.h
 * @brief PvMonitorFactory: one PvMonitor per PV name for the whole program (a
 *        singleton): widgets showing the same PV share one monitor.
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef PVMONITORFACTORY_H
#define PVMONITORFACTORY_H

#include <QObject>
#include<pvmonitor.h>

/** @brief Hands out one PvMonitor per PV name. */
class PvMonitorFactory : public QObject
{
    Q_OBJECT
public:
    static PvMonitorFactory* getInstance();
    ~PvMonitorFactory();


    /** @brief explicit PvMonitorFactory(QObject *parent = 0); */
    PvMonitor * getPvMonitor(const QString & pvnm);

signals:

public slots:

private:
   QHash<QString,PvMonitor *> pvmonitorFactory;


   /// Singleton Related Declaration

   explicit PvMonitorFactory(QObject *parent = 0);
   PvMonitorFactory(const PvMonitorFactory&);
   PvMonitorFactory & operator=(const PvMonitorFactory&);
   static bool instance_exists;
   static PvMonitorFactory* _theOnlyInstance;


   /// end of Singleton Related Declaration
};

#endif // PVMONITORFACTORY_H
