# SPDX-License-Identifier: LicenseRef-PARAS
# psuApp: the psu support library and the psu IOC.
#
#   make                 lib/<OS>/libpsuSupport.a, dbd/psuSupport.dbd,
#                        db/psu.db, bin/<OS>/psu
#
# The library holds this App's device support (DTYP "psu") and its
# module registration; other TOPs can link it (lib) and load its .dbd.
TOP = ..
include $(TOP)/configure/CONFIG

# Support library -> $(TOP)/lib/$(OS)/libpsuSupport.a
LIBRARY = psuSupport
psuSupport_SRCS = psuDevice.cpp devpsu.cpp avginRecord.cpp psuModule.cpp

# Device definitions -> $(TOP)/dbd, databases -> $(TOP)/db
DBD = psuSupport.dbd
DB  = psu.db

# The IOC, linked with the library above and the PARAS core
PROD_IOC = psu
psu_SRCS = psuMain.cpp
psu_LIBS = psuSupport paras-server paras-client paras-core

include $(TOP)/configure/RULES_APP
