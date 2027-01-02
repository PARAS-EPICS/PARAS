// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief psuIoc: IOC application for power supplies, built on the installed
 *        PARAS-FRAMEWORK and the psuSupport module (both outside the PARAS
 *        tree).
 *
 *   psuIoc --port PS1=192.168.1.50:5025[,pollMs] [--port ...]
 *          [-m "P=..,PORT=PS1"] db-file... [--no-shell]
 *
 * The --port options configure the supplies; everything else is the
 * standard paras-ioc command line (paras::iocMain).
 */
#include <paras/ParasFramework.h>
#include "PsuDevice.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

PARAS_USE_MODULE(psuSupport);

/**
 * @brief psuIoc: --port NAME=host:port defines a power-supply port, the other
 *        arguments go to paras::iocMain() (st.cmd or .db files).
 */
int main(int argc, char** argv)
{
    std::vector<char*> rest;
    rest.push_back(argv[0]);
    for(int i = 1; i < argc; ++i)
    {
        if(std::strcmp(argv[i], "--port") == 0 && i + 1 < argc)
        {
            std::string error;
            if(!psu::configurePortSpec(argv[++i], error))
            {
                std::fprintf(stderr, "psuIoc: --port %s\n", error.c_str());
                return 1;
            }
            continue;
        }
        rest.push_back(argv[i]);
    }
    if(psu::allPorts().empty())
        std::fprintf(stderr, "psuIoc: no --port NAME=host:port given; PSU records will fail to load\n");

    return paras::iocMain(static_cast<int>(rest.size()), rest.data(),
                          [](paras::Ioc& ioc) { return ioc.addModule(PARAS_MODULE_REF(psuSupport)); });
}
