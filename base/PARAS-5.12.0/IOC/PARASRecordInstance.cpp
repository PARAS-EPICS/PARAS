// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PARASRecordInstance.cpp
 * @brief PARASRecordInstance (PARASRecordInstance.h): the IOC's run-time state
 *        of one record.
 *
 * Its destructor gives the device support's private data back to that support
 * (destroyPrivateData).
 */
#include "PARASRecordInstance.h"
#include "DeviceSupport.h"

/** @brief An empty instance: no supports, passive, nothing queued. */
PARASRecordInstance::PARASRecordInstance()
    : recordSupport(0),
      deviceSupport(0),
      devicePrivate(0),
      linkAlarmRaised(false),
      linkAlarmMessage(),
      addedToDatabase(false),
      scanMode(ScanPassive),
      scanPeriodMs(0),
      scanPriority(0),
      ioScanList(0),
      forwardLink(0),
      timeStampEvent(0),
      processAtInit(false),
      initProcessed(false),
      mdel(0.0),
      adel(0.0),
      monitorState(),
      asyncCapable(false),
      asyncState(AsyncIdle),
      asyncOverruns(0)
{
}

/** @brief Frees the device support's private data. */
PARASRecordInstance::~PARASRecordInstance()
{
    if(devicePrivate != 0 && deviceSupport != 0)
    {
        deviceSupport->destroyPrivateData(devicePrivate);
        devicePrivate = 0;
    }
}
