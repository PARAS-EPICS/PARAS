// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file adcMain.cpp
 * @brief adc: a PARAS IOC with the adc driver.
 *
 *   PC (sim model):  cd iocBoot/iocadc && ../../bin/LINUX/adc st.cmd
 *   board:           make TARGET=FREERTOS_ZYNQMP_BZ10V2, BOOT.BIN on the SD card
 *
 * The driver type must be registered before st.cmd loads the board file
 * (halLoadBoard creates the drivers the board names).
 */
#include "ParasIoc.h"

#include "adcDriver.h"

/**
 * @brief The setup function (the lambda) runs before st.cmd: register the
 *        driver type "adc", so the board file st.cmd loads can create instances
 *        of it.
 */
int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv, [](paras::Ioc& ioc) {
        (void)ioc;
        return adc::registerDriver();
    });
}
