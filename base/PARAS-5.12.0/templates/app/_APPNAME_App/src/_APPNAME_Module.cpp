// SPDX-License-Identifier: _LICENSE_
/**
 * @file _APPNAME_Module.cpp
 * @brief _APPNAME_ support module: registers the device support implementations
 *        (the EPICS registrar).
 *
 * The DTYP names are in _APPNAME_Support.dbd, which st.cmd loads with
 * dbLoadDatabase after the module is added.
 *
 * An IOC uses it with:
 *   PARAS_USE_MODULE(_APPNAME_);
 *   ioc.addModule(PARAS_MODULE_REF(_APPNAME_));
 */
#include "ParasModule.h"

#ifndef APP_VERSION
#define APP_VERSION "0.0.0"
#endif

class DeviceSupport;
DeviceSupport* _APPNAME__devAi();
DeviceSupport* _APPNAME__devAo();
DeviceSupport* _APPNAME__devBi();
DeviceSupport* _APPNAME__devBo();

/** @brief The module: registers this application's device supports. */
PARAS_MODULE(_APPNAME_, APP_VERSION)
{
    return module.deviceSupport("devAi_APPNAME_", _APPNAME__devAi()) &&
           module.deviceSupport("devAo_APPNAME_", _APPNAME__devAo()) &&
           module.deviceSupport("devBi_APPNAME_", _APPNAME__devBi()) &&
           module.deviceSupport("devBo_APPNAME_", _APPNAME__devBo());
}
