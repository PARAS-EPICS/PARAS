# SPDX-License-Identifier: LicenseRef-PARAS
# llrfApp: the LLRF acquisition IOC.
TOP = ..
include $(TOP)/configure/CONFIG

PROD_IOC  = llrf
llrf_SRCS = llrfMain.cpp LlrfAcq.cpp LlrfDsp.cpp LlrfSim.cpp
DB        = llrf.db nohw.db

# Unit test of the processing (make test): no IOC, no HAL.
TESTPROD          = LlrfDspTest
LlrfDspTest_SRCS  = test/LlrfDspTest.cpp LlrfDsp.cpp
LlrfDspTest_LIBS  = paras-core
TEST_TARGETS      = run-dsp-test

include $(TOP)/configure/RULES_APP

run-dsp-test: testprod
	$(O)/LlrfDspTest
