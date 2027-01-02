// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file paras-ioc-main.cpp
 * @brief paras-ioc: the standard PARAS-FRAMEWORK IOC (as EPICS softIoc).
 *
 *   paras-ioc [-d module.dbd]... [-m "P=..,R=.."] [--no-shell] db-file...
 */
#include "ParasIoc.h"

/** @brief paras-ioc: the generic IOC program (paras::iocMain()). */
int main(int argc, char** argv)
{
    return paras::iocMain(argc, argv);
}
