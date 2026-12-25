// SPDX-License-Identifier: LicenseRef-PARAS
#include "PARASRecordInstance.h"
#include "DeviceSupport.h"

PARASRecordInstance::PARASRecordInstance()
    : recordSupport(0),
      deviceSupport(0),
      devicePrivate(0),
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

PARASRecordInstance::~PARASRecordInstance()
{
    if(devicePrivate != 0 && deviceSupport != 0)
    {
        deviceSupport->destroyPrivateData(devicePrivate);
        devicePrivate = 0;
    }
}
