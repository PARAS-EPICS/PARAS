# SPDX-License-Identifier: _LICENSE_
# _APPNAME_App: the _APPNAME_ driver (paras::Driver, DTYP "Driver"), its sim
# model, the _APPNAME_ IOC and the driver's test.
#
#   make                   lib/<target>/lib_APPNAME_Support.a, db/_APPNAME_.db, bin/<target>/_APPNAME_
#                          (a board target: the IOC image and BOOT.BIN)
#   make test              (TARGET=LINUX) _APPNAME_DriverTest against the sim model
#
# Other TOPs can link lib_APPNAME_Support and call _APPNAME_::registerDriver().
TOP = ..
include $(TOP)/configure/CONFIG

# The driver -> $(TOP)/lib/<target>/lib_APPNAME_Support.a
LIBRARY = _APPNAME_Support
_APPNAME_Support_SRCS = _APPNAME_Driver.cpp _APPNAME_Sim.cpp

DB = _APPNAME_.db

# The IOC
PROD_IOC = _APPNAME_
_APPNAME__SRCS = _APPNAME_Main.cpp
_APPNAME__LIBS = _APPNAME_Support paras-server paras-client paras-core

# The driver test (make test, host target)
TESTPROD = _APPNAME_DriverTest
_APPNAME_DriverTest_SRCS = test/_APPNAME_DriverTest.cpp
_APPNAME_DriverTest_LIBS = _APPNAME_Support paras-server paras-client paras-core
TEST_TARGETS = test-_APPNAME_-driver

include $(TOP)/configure/RULES_APP

.PHONY: test-_APPNAME_-driver
test-_APPNAME_-driver: $(O)/_APPNAME_DriverTest
	$(O)/_APPNAME_DriverTest
