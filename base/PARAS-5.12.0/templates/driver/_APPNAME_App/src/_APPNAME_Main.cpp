// SPDX-License-Identifier: _LICENSE_
/**
 * @file _APPNAME_Main.cpp
 * @brief _APPNAME_: a PARAS IOC with the _APPNAME_ driver.
 *
 *   PC (sim model):  cd iocBoot/ioc_APPNAME_ && ../../bin/LINUX/_APPNAME_ st.cmd
 *   board:           make TARGET=FREERTOS_ZYNQMP_BZ10V2, BOOT.BIN on the SD card
 *
 * The driver type must be registered before st.cmd loads the board file
 * (halLoadBoard creates the drivers the board names).
 */
#include "ParasIoc.h"

#include "_APPNAME_Driver.h"

/**
 * @brief The IOC program: paras::iocMain() after registering the driver type.
 */
int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) {
        (void)ioc;
        return _APPNAME_::registerDriver();
    });
}
