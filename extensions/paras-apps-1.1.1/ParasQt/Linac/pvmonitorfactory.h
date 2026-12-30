/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PVMONITORFACTORY_H
#define PVMONITORFACTORY_H

#include <QObject>
#include<pvmonitor.h>

class PvMonitorFactory : public QObject
{
    Q_OBJECT
public:
    static PvMonitorFactory* getInstance();
    ~PvMonitorFactory();


    //explicit PvMonitorFactory(QObject *parent = 0);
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
