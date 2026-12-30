# SPDX-License-Identifier: _LICENSE_
# _APPNAME_App: the _APPNAME_ support library and the _APPNAME_ IOC.
#
#   make                 lib/<OS>/lib_APPNAME_Support.a, dbd/_APPNAME_Support.dbd,
#                        db/_APPNAME_.db, bin/<OS>/_APPNAME_
#
# The library holds this App's device support (DTYP "_APPNAME_") and its
# module registration; other TOPs can link it (lib) and load its .dbd.
TOP = ..
include $(TOP)/configure/CONFIG

# Support library -> $(TOP)/lib/$(OS)/lib_APPNAME_Support.a
LIBRARY = _APPNAME_Support
_APPNAME_Support_SRCS = _APPNAME_Device.cpp dev_APPNAME_.cpp _APPNAME_Module.cpp

# Device definitions -> $(TOP)/dbd, databases -> $(TOP)/db
DBD = _APPNAME_Support.dbd
DB  = _APPNAME_.db

# The IOC, linked with the library above and the PARAS core
PROD_IOC = _APPNAME_
_APPNAME__SRCS = _APPNAME_Main.cpp
_APPNAME__LIBS = _APPNAME_Support paras-server paras-client paras-core

include $(TOP)/configure/RULES_APP
