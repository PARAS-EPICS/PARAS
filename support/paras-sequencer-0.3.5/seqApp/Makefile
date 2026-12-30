# SPDX-License-Identifier: LicenseRef-PARAS
# seqApp: paras-sequencer, state machines over PVA and CA (docs/DESIGN.md).
#
# libparas-seq: the engine and the loader (OSAL only: Linux and the RTOS
# targets). seqApp: the Linux IOC that runs machines through the PARAS client
# and publishes their status records (step 2). The board build is step 3.
TOP = ..
include $(TOP)/configure/CONFIG

LIBRARY            = paras-seq
paras-seq_SRCS     = SeqEngine.cpp SeqLoader.cpp

PROD_IOC           = seqApp
seqApp_SRCS        = seqMain.cpp seqModule.cpp DevSeq.cpp DevRun.cpp SeqService.cpp SeqClientBackend.cpp SeqRun.cpp
seqApp_LIBS        = paras-seq paras-server paras-client paras-core

TESTPROD           = SeqEngineTest SeqLoaderTest
SeqEngineTest_SRCS = test/SeqEngineTest.cpp
SeqEngineTest_LIBS = paras-seq paras-server paras-core
SeqLoaderTest_SRCS = test/SeqLoaderTest.cpp
SeqLoaderTest_LIBS = paras-seq paras-server paras-core
TEST_TARGETS       = run-engine-test run-loader-test run-draw-test run-app-test run-run-test

# seqApp needs PARAS 5.4.0 (Ioc::addStartupCommand for seqLoad, FTVL STRING
# waveforms for CMDS, the refusal as the PUT message).
ifneq ($(PARAS_CORE_VERSION),)
ifneq ($(firstword $(shell printf '%s\n' 5.4.0 $(PARAS_CORE_VERSION) | sort -V)),5.4.0)
$(error seqApp needs PARAS 5.4.0 or later; $(PARAS) is $(PARAS_CORE_VERSION))
endif
endif

include $(TOP)/configure/RULES_APP

run-engine-test: testprod
	$(O)/SeqEngineTest
run-loader-test: testprod
	$(O)/SeqLoaderTest $(TOP)/seq
run-draw-test:
	python3 test/test_pseq_draw.py $(TOP)
run-app-test: $(BIN_DIR)/seqApp
	TOP=$(abspath $(TOP)) BIN=$(abspath $(BIN_DIR)) PARAS=$(PARAS) python3 test/test_seqapp.py
run-run-test: $(BIN_DIR)/seqApp
	TOP=$(abspath $(TOP)) BIN=$(abspath $(BIN_DIR)) PARAS=$(PARAS) python3 test/test_seqrun.py
.PHONY: run-engine-test run-loader-test run-draw-test run-app-test run-run-test
