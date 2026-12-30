# SPDX-License-Identifier: LicenseRef-PARAS
# addaApp: the adda driver (paras::Driver, DTYP "Driver"), its sim
# model, the adda IOC and the driver's test.
#
#   make                   lib/<target>/libaddaSupport.a, db/adda.db, bin/<target>/adda
#                          (a board target: the IOC image and BOOT.BIN)
#   make test              (TARGET=LINUX) addaDriverTest against the sim model
#
# Other TOPs can link libaddaSupport and call adda::registerDriver().
TOP = ..
include $(TOP)/configure/CONFIG

# The driver -> $(TOP)/lib/<target>/libaddaSupport.a
LIBRARY = addaSupport
addaSupport_SRCS = addaDriver.cpp addaSim.cpp

DB = adda.db

# The IOC
PROD_IOC = adda
adda_SRCS = addaMain.cpp
adda_LIBS = addaSupport paras-server paras-client paras-core

# The driver test (make test, host target)
TESTPROD = addaDriverTest
addaDriverTest_SRCS = test/addaDriverTest.cpp
addaDriverTest_LIBS = addaSupport paras-server paras-client paras-core
TEST_TARGETS = test-adda-driver

include $(TOP)/configure/RULES_APP

.PHONY: test-adda-driver
test-adda-driver: $(O)/addaDriverTest
	$(O)/addaDriverTest
