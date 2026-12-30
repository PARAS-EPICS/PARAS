# SPDX-License-Identifier: LicenseRef-PARAS
# adcApp: the adc driver (paras::Driver, DTYP "Driver"), its sim
# model, the adc IOC and the driver's test.
#
#   make                   lib/<target>/libadcSupport.a, db/adc.db, bin/<target>/adc
#                          (a board target: the IOC image and BOOT.BIN)
#   make test              (TARGET=LINUX) adcDriverTest against the sim model
#
# Other TOPs can link libadcSupport and call adc::registerDriver().
TOP = ..
include $(TOP)/configure/CONFIG

# The driver -> $(TOP)/lib/<target>/libadcSupport.a
LIBRARY = adcSupport
adcSupport_SRCS = adcDriver.cpp adcSim.cpp

DB = adc.db

# The IOC
PROD_IOC = adc
adc_SRCS = adcMain.cpp
adc_LIBS = adcSupport paras-server paras-client paras-core

# The driver test (make test, host target)
TESTPROD = adcDriverTest
adcDriverTest_SRCS = test/adcDriverTest.cpp
adcDriverTest_LIBS = adcSupport paras-server paras-client paras-core
TEST_TARGETS = test-adc-driver

include $(TOP)/configure/RULES_APP

.PHONY: test-adc-driver
test-adc-driver: $(O)/adcDriverTest
	$(O)/adcDriverTest
