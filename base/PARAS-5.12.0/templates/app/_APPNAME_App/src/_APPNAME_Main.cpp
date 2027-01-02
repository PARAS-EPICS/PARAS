// SPDX-License-Identifier: _LICENSE_
/**
 * @file _APPNAME_Main.cpp
 * @brief _APPNAME_: a PARAS IOC with the _APPNAME_ support module.
 *
 *   cd iocBoot/ioc_APPNAME_ && ../../bin/LINUX/_APPNAME_ st.cmd
 */
#include "ParasIoc.h"
#include "ParasModule.h"

PARAS_USE_MODULE(_APPNAME_);

/** @brief The IOC program: paras::iocMain() with this application's module. */
int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) {
        return ioc.addModule(PARAS_MODULE_REF(_APPNAME_));
    });
}
