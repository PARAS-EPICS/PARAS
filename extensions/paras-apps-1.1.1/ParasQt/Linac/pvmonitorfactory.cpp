// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file pvmonitorfactory.cpp
 * @brief PvMonitorFactory implementation: a map from PV name to PvMonitor,
 *        created on first request.
 */
#include "pvmonitorfactory.h"
#include <QDebug>


bool PvMonitorFactory::instance_exists;
PvMonitorFactory * PvMonitorFactory::_theOnlyInstance;


/** @brief An empty factory. */
PvMonitorFactory::PvMonitorFactory( QObject *parent) : QObject(parent)
{

}

PvMonitor * PvMonitorFactory::getPvMonitor(const QString & pvnm)
{
    if(pvmonitorFactory.contains(pvnm))
    {
        return pvmonitorFactory.value(pvnm);
    }
    else
    {

     //   qDebug() <<pvnm<<qgetenv(QString("PRECISION_OF_DISPALY_%1").arg(pvnm).
     //                                  toLocal8Bit().constData());

        PvMonitor *pvm = new PvMonitor(pvnm,this);
        pvmonitorFactory.insert(pvnm,pvm);
        return pvm;
    }
}


/** @brief Forgets the single instance. */
PvMonitorFactory::~PvMonitorFactory()
{

  instance_exists = false;
  delete _theOnlyInstance ;

}


/** @brief The single factory (created on first use). */
PvMonitorFactory*  PvMonitorFactory::getInstance()
{
    if(!instance_exists)    {
        _theOnlyInstance = new PvMonitorFactory();
        instance_exists = true;
        return _theOnlyInstance;
    }   else    {
        return _theOnlyInstance;
    }
}
