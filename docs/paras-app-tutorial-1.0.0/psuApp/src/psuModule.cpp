// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file psuModule.cpp
 * @brief psu support module: registers the device support implementations (the
 *        EPICS registrar).
 *
 * The DTYP names are in psuSupport.dbd, which st.cmd loads with dbLoadDatabase
 * after the module is added.
 *
 * An IOC uses it with:
 *   PARAS_USE_MODULE(psu);
 *   ioc.addModule(PARAS_MODULE_REF(psu));
 */
#include "ParasModule.h"
#include "avginRecord.h"

#ifndef APP_VERSION
#define APP_VERSION "0.0.0"
#endif

class DeviceSupport;
/**
 * @brief The device support objects live in devpsu.cpp; these functions hand
 *        them over without making their classes public.
 */
DeviceSupport* psu_devAi();
DeviceSupport* psu_devAo();
DeviceSupport* psu_devBi();
DeviceSupport* psu_devBo();
DeviceSupport* psu_devAvgin();

static AvginRecordSupport s_avgin;

/** @brief Module psu: registers the device supports of this application. */
PARAS_MODULE(psu, APP_VERSION)
{
    return module.recordType("avgin", &AvginRecordSupport::createRecord, &s_avgin) &&   // a new record type
           module.deviceSupport("devAvginPsu", psu_devAvgin()) &&                     // its device support
           module.deviceSupport("devAipsu", psu_devAi()) &&
           module.deviceSupport("devAopsu", psu_devAo()) &&
           module.deviceSupport("devBipsu", psu_devBi()) &&
           module.deviceSupport("devBopsu", psu_devBo());
}
