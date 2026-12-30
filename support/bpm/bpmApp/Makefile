# SPDX-License-Identifier: LicenseRef-PARAS
# bpmApp: the bpm support library and the bpm IOC.
#
#   make                 lib/<OS>/libbpmSupport.a, dbd/bpmSupport.dbd,
#                        db/bpm.db, bin/<OS>/bpm
#
# The library holds the bpm record type, its device supports and its
# module registration; other TOPs can link it (lib) and load its .dbd.
TOP = ..
include $(TOP)/configure/CONFIG

# Support library -> $(TOP)/lib/$(OS)/libbpmSupport.a
LIBRARY = bpmSupport
bpmSupport_SRCS = BpmRecordSupport.cpp DevBpmSoft.cpp DevBpmSim.cpp bpmModule.cpp

# Device definitions -> $(TOP)/dbd, databases -> $(TOP)/db
DBD = bpmSupport.dbd
DB  = bpm.db bpmSoft.db

# The IOC, linked with the library above and the PARAS core
PROD_IOC = bpm
bpm_SRCS = bpmMain.cpp
bpm_LIBS = bpmSupport paras-server paras-client paras-core

include $(TOP)/configure/RULES_APP
