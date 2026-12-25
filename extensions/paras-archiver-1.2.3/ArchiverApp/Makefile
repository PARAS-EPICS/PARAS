# SPDX-License-Identifier: LicenseRef-PARAS
# ArchiverApp: the PARAS data archiver (docs/ARCHIVER.md).
#   paras-archiver          PVs over CA or PVA to PostgreSQL, Redis, MongoDB or files
#   paras-archive           retrieval CLI: history, values at a time, MASAR snapshots, restore
#   paras-archive-service   the same as a pvAccess RPC service (Python and Qt snapshot tools)
#   libParasArchiveClient.a the service client and restore, for C++/Qt GUIs
#                           (tools/masar/qt/paras_archive_client.pri)
TOP = ..
include $(TOP)/configure/CONFIG

# ---- Optional storage libraries ------------------------------------------------------
# MongoDB storage is built when the C++ driver (mongocxx/bsoncxx) is found:
#   1. ARCHIVER_MONGO_PREFIX=<dir>  (headers in <dir>/include/{mongocxx,bsoncxx}/v_noabi,
#                                    libraries in <dir>/lib64 or <dir>/lib)
#   2. pkg-config libmongocxx
#   3. a well-known prefix: /usr/local/share/mongo-c-driver, /usr/local, /opt/mongo-cxx-driver
# ARCHIVER_MONGO=n builds without it; `make archiver-info` shows the result.
ARCHIVER_MONGO_KNOWN_PREFIXES := /usr/local/share/mongo-c-driver /usr/local /opt/mongo-cxx-driver
ARCHIVER_MONGO_HAS_PREFIX = $(wildcard $(1)/include/mongocxx/v_noabi/mongocxx/client.hpp)
ifneq ($(ARCHIVER_MONGO_PREFIX),)
ARCHIVER_MONGO_FOUND := prefix
else ifeq ($(shell pkg-config --exists libmongocxx 2>/dev/null && echo y),y)
ARCHIVER_MONGO_FOUND := pkg-config
else
ARCHIVER_MONGO_PREFIX := $(firstword $(foreach p,$(ARCHIVER_MONGO_KNOWN_PREFIXES),$(if $(call ARCHIVER_MONGO_HAS_PREFIX,$(p)),$(p))))
ARCHIVER_MONGO_FOUND := $(if $(ARCHIVER_MONGO_PREFIX),prefix)
endif
ARCHIVER_MONGO ?= $(if $(ARCHIVER_MONGO_FOUND),y,n)
ifeq ($(ARCHIVER_MONGO),y)
ifeq ($(ARCHIVER_MONGO_FOUND),pkg-config)
ARCHIVER_MONGO_INCLUDE := $(shell pkg-config --cflags libmongocxx)
ARCHIVER_MONGO_LIBDIR := $(shell pkg-config --variable=libdir libmongocxx)
ARCHIVER_MONGO_LIBS := $(shell pkg-config --libs libmongocxx) -Wl,-rpath,$(ARCHIVER_MONGO_LIBDIR)
else
ARCHIVER_MONGO_INCLUDE := -I$(ARCHIVER_MONGO_PREFIX)/include/mongocxx/v_noabi -I$(ARCHIVER_MONGO_PREFIX)/include/bsoncxx/v_noabi
ARCHIVER_MONGO_LIBDIR := $(firstword $(foreach d,lib64 lib,$(if $(wildcard $(ARCHIVER_MONGO_PREFIX)/$(d)/libmongocxx.*),$(ARCHIVER_MONGO_PREFIX)/$(d))))
ARCHIVER_MONGO_LIBS := -L$(ARCHIVER_MONGO_LIBDIR) -Wl,-rpath,$(ARCHIVER_MONGO_LIBDIR) -lmongocxx -lbsoncxx
endif
# Newer drivers need C++17; older 3.x drivers compile with it as well.
ARCHIVER_MONGO_STD ?= -std=c++17
ARCHIVER_MONGO_CFLAGS := -DPARAS_WITH_MONGO $(ARCHIVER_MONGO_INCLUDE)
endif
# HDF5: optional for scalar archiving; hybrid waveform storage needs it. Found by
# pkg-config (hdf5, or hdf5-serial on Debian/Ubuntu), else by its header in
# ARCHIVER_HDF5_PREFIX or the usual places (RHEL's hdf5-devel has no .pc file).
ARCHIVER_HDF5_PC := $(firstword $(foreach m,hdf5 hdf5-serial,$(if $(shell pkg-config --exists $(m) 2>/dev/null && echo y),$(m))))
ARCHIVER_HDF5_HEADER_DIRS := $(if $(ARCHIVER_HDF5_PREFIX),$(ARCHIVER_HDF5_PREFIX)/include,/usr/include /usr/include/hdf5/serial /usr/local/include)
ARCHIVER_HDF5_INCDIR := $(firstword $(foreach d,$(ARCHIVER_HDF5_HEADER_DIRS),$(if $(wildcard $(d)/hdf5.h),$(d))))
ifneq ($(ARCHIVER_HDF5_PREFIX),)
ARCHIVER_HDF5_FOUND := $(if $(ARCHIVER_HDF5_INCDIR),prefix)
else ifneq ($(ARCHIVER_HDF5_PC),)
ARCHIVER_HDF5_FOUND := pkg-config
else
ARCHIVER_HDF5_FOUND := $(if $(ARCHIVER_HDF5_INCDIR),header)
endif
ARCHIVER_HDF5 ?= $(if $(ARCHIVER_HDF5_FOUND),y,n)
ifeq ($(ARCHIVER_HDF5),y)
ifeq ($(ARCHIVER_HDF5_FOUND),pkg-config)
ARCHIVER_HDF5_CFLAGS ?= -DPARAS_WITH_HDF5 $(shell pkg-config --cflags $(ARCHIVER_HDF5_PC))
ARCHIVER_HDF5_LIBS ?= $(shell pkg-config --libs $(ARCHIVER_HDF5_PC))
else
ARCHIVER_HDF5_LIBDIR := $(if $(ARCHIVER_HDF5_PREFIX),$(firstword $(foreach d,lib64 lib,$(if $(wildcard $(ARCHIVER_HDF5_PREFIX)/$(d)/libhdf5.*),$(ARCHIVER_HDF5_PREFIX)/$(d)))))
ARCHIVER_HDF5_CFLAGS ?= -DPARAS_WITH_HDF5 -I$(ARCHIVER_HDF5_INCDIR)
ARCHIVER_HDF5_LIBS ?= $(if $(ARCHIVER_HDF5_LIBDIR),-L$(ARCHIVER_HDF5_LIBDIR) -Wl,-rpath,$(ARCHIVER_HDF5_LIBDIR)) -lhdf5
endif
endif
# PostgreSQL and Redis need no client library (own protocol clients on the OSAL
# socket API): ARCHIVER_DB_POSTGRES=y|n, ARCHIVER_DB_REDIS=y|n (default y).
ARCHIVER_DB_POSTGRES ?= y
ARCHIVER_DB_REDIS ?= y
ARCHIVER_DB_CFLAGS := $(if $(filter y,$(ARCHIVER_DB_POSTGRES)),-DPARAS_DB_WITH_POSTGRES) $(if $(filter y,$(ARCHIVER_DB_REDIS)),-DPARAS_DB_WITH_REDIS)

USR_CPPFLAGS += -Isrc/DBLayer -Isrc/Retrieval $(ARCHIVER_DB_CFLAGS) $(ARCHIVER_MONGO_CFLAGS) $(ARCHIVER_HDF5_CFLAGS)
USR_CXXFLAGS += $(if $(filter y,$(ARCHIVER_MONGO)),$(ARCHIVER_MONGO_STD))
STORAGE_LIBS := $(ARCHIVER_MONGO_LIBS) $(ARCHIVER_HDF5_LIBS)

# ---- Programs ------------------------------------------------------------------------
DBLAYER_SRCS := DBLayer/DBSample.cpp DBLayer/DBFactory.cpp DBLayer/Common/DBCrypto.cpp DBLayer/Common/DBNet.cpp \
    DBLayer/Files/DBFiles.cpp DBLayer/Mongo/DBMongo.cpp DBLayer/Chunks/DBChunks.cpp \
    $(if $(filter y,$(ARCHIVER_DB_POSTGRES)),DBLayer/PostgreSQL/PgClient.cpp DBLayer/PostgreSQL/DBPostgres.cpp) \
    $(if $(filter y,$(ARCHIVER_DB_REDIS)),DBLayer/Redis/RespClient.cpp DBLayer/Redis/DBRedis.cpp)
ARCHIVER_SRCS := Archiver.cpp ArchiverConfig.cpp ArchiverDB.cpp HDF5Storage.cpp $(DBLAYER_SRCS)

PROD = paras-archiver paras-archive paras-archive-service
paras-archiver_SRCS = main.cpp $(ARCHIVER_SRCS)
paras-archiver_SYS_LIBS = $(STORAGE_LIBS)
paras-archive_SRCS = Retrieval/paras_archive.cpp Retrieval/Restore.cpp Retrieval/ArchiveRpcClient.cpp \
    Retrieval/ArchiveRuns.cpp Retrieval/ArchiveQuery.cpp $(ARCHIVER_SRCS)
paras-archive_SYS_LIBS = $(STORAGE_LIBS)
# The RPC service is served by a PARAS IOC: it needs the server library.
paras-archive-service_SRCS = Retrieval/paras_archive_service.cpp Retrieval/ArchiveService.cpp \
    Retrieval/ArchiveQuery.cpp ArchiverConfig.cpp ArchiverDB.cpp HDF5Storage.cpp $(DBLAYER_SRCS)
paras-archive-service_LIBS = paras-server paras-client paras-core
paras-archive-service_SYS_LIBS = $(STORAGE_LIBS)

LIBRARY = ParasArchiveClient
ParasArchiveClient_SRCS = Retrieval/ArchiveQuery.cpp Retrieval/ArchiveRpcClient.cpp Retrieval/Restore.cpp \
    DBLayer/DBSample.cpp

# ---- Tests ---------------------------------------------------------------------------
TESTPROD = ArchiverTest ArchiverConfigMcdcTest DBLayerTest WaveformLoadGenerator
ArchiverTest_SRCS = test/ArchiverTest.cpp $(ARCHIVER_SRCS)
ArchiverTest_SYS_LIBS = $(STORAGE_LIBS)
ArchiverConfigMcdcTest_SRCS = test/ArchiverConfigMcdcTest.cpp $(ARCHIVER_SRCS)
ArchiverConfigMcdcTest_SYS_LIBS = $(STORAGE_LIBS)
DBLayerTest_SRCS = test/DBLayerTest.cpp $(DBLAYER_SRCS)
DBLayerTest_SYS_LIBS = $(ARCHIVER_MONGO_LIBS)
WaveformLoadGenerator_SRCS = test/WaveformLoadGenerator.cpp
ifeq ($(ARCHIVER_HDF5),y)
TESTPROD += ArchiverHDF5Test
ArchiverHDF5Test_SRCS = test/ArchiverHDF5Test.cpp $(ARCHIVER_SRCS)
ArchiverHDF5Test_SYS_LIBS = $(STORAGE_LIBS)
endif
ifeq ($(ARCHIVER_MONGO),y)
TESTPROD += ArchiverMongoTest
ArchiverMongoTest_SRCS = test/ArchiverMongoTest.cpp $(ARCHIVER_SRCS)
ArchiverMongoTest_SYS_LIBS = $(STORAGE_LIBS)
endif

# The test scripts take a "build directory" with every program they start:
# this App's programs and test programs, and the core's IOC and client tools.
TESTBIN := $(O)/testbin
CORE_BIN := $(PARAS)/bin/$(TARGET)
CORE_DBD := $(PARAS)/dbd/parasSupport.dbd
.PHONY: testbin
testbin: all testprod
	@mkdir -p $(TESTBIN)
	@for f in $(addprefix $(BIN_DIR)/,$(PROD)) $(addprefix $(O)/,$(TESTPROD)) $(CORE_BIN)/*; do \
	   ln -sf $$(readlink -f $$f) $(TESTBIN)/; done
	@test -x $(TESTBIN)/CAPVAServerDemo || { echo "the core needs CA and PVA (bin/$(TARGET)/CAPVAServerDemo)"; exit 1; }

TEST_TARGETS = test-archiver-config-mcdc test-dblayer test-archiver test-archive-retrieval check-archive-client-lib
test-archiver-config-mcdc: testprod
	./$(O)/ArchiverConfigMcdcTest
test-dblayer: testprod
	python3 $(TOP)/tests/dblayer_test.py ./$(O)/DBLayerTest $(O)/dblayer-test
test-archiver: testbin check-archiver-mongo test-archiver-hdf5
	ARCHIVER_EXAMPLES=$(TOP)/config python3 $(TOP)/tests/archiver_test.py $(TESTBIN)/ArchiverTest $(TESTBIN)/paras-archiver $(TESTBIN)/CAPVAServerDemo $(CORE_DBD)
test-archive-retrieval: testbin check-masar-viewer
	python3 $(TOP)/tests/archive_retrieval_test.py $(TESTBIN) $(CORE_DBD)
# Sustained load (not part of make test): PARAS_LOAD_SECONDS=600 for 10 minutes.
test-archiver-load: testbin
	PARAS_LOAD_STRICT=$${PARAS_LOAD_STRICT:-1} python3 $(TOP)/tests/archiver_load_test.py $(TESTBIN) $(CORE_DBD)
ifeq ($(ARCHIVER_MONGO),y)
test-archiver-mongo: testbin
	python3 $(TOP)/tests/archiver_mongo_test.py $(TESTBIN)/ArchiverMongoTest $(TESTBIN)/CAPVAServerDemo $(CORE_DBD)
else
test-archiver-mongo:
	@echo "test-archiver-mongo: no MongoDB C++ driver found (make archiver-info)"; exit 1
endif
ifeq ($(ARCHIVER_HDF5),y)
test-archiver-hdf5: testprod
	./$(O)/ArchiverHDF5Test $(O)/archiver-hdf5-test
else
test-archiver-hdf5: check-archiver-hdf5
	@echo "test-archiver-hdf5: no HDF5 library found (make archiver-info); compile check only"
endif
# Compile checks against stand-in headers (no driver or library needed).
check-archiver-mongo:
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++17 -fsyntax-only -MF /dev/null -DPARAS_WITH_MONGO -I$(TOP)/tests/mongostub src/DBLayer/Mongo/DBMongo.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++17 -fsyntax-only -MF /dev/null -DPARAS_WITH_MONGO -I$(TOP)/tests/mongostub test/ArchiverMongoTest.cpp
	@echo "check-archiver-mongo: DBMongo.cpp and ArchiverMongoTest.cpp compile against the mongocxx stand-in headers"
check-archiver-hdf5:
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -fsyntax-only -MF /dev/null -DPARAS_WITH_HDF5 -I$(TOP)/tests/hdf5stub src/HDF5Storage.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -fsyntax-only -MF /dev/null -DPARAS_WITH_HDF5 -I$(TOP)/tests/hdf5stub test/ArchiverHDF5Test.cpp
	@echo "check-archiver-hdf5: HDF5Storage.cpp and ArchiverHDF5Test.cpp compile against the HDF5 stand-in header"
# MasarViewer (paras-apps: PARAS_APPS in configure/CONFIG_SITE; PARAS 5.6.4 and
# earlier: the core's tools/ParasQt) and ParasArchiveClient compile against Qt
# stand-in headers; build them for real with qmake (paras-apps).
MASAR_QT := $(firstword $(wildcard $(PARAS_APPS)/ParasQt $(PARAS)/tools/ParasQt))
MASAR_APP := $(if $(wildcard $(PARAS_APPS)/ParasQt),$(PARAS_APPS)/Apps/MasarViewer,$(MASAR_QT)/Apps/MasarViewer)
MASAR_VIEWER_SOURCES := $(TOP)/tools/masar/qt/ParasArchiveClient.cpp \
    $(MASAR_APP)/MasarWindow.cpp $(MASAR_APP)/main.cpp
check-masar-viewer:
	@if [ ! -f "$(MASAR_APP)/MasarWindow.cpp" ]; then \
	   echo " check-masar-viewer: skipped (no MasarViewer: set PARAS_APPS to paras-apps)"; exit 0; fi; \
	 for f in $(MASAR_VIEWER_SOURCES); do \
	  $(CXX) -std=c++17 -fsyntax-only $(CPPFLAGS) -I$(TOP)/tests/qtstub -I$(TOP)/tools/masar/qt \
	      -I$(MASAR_QT)/Core $$f || exit 1; done; \
	 echo "check-masar-viewer: MasarViewer ($(MASAR_APP)) and ParasArchiveClient compile against the Qt stand-in headers"
# libParasArchiveClient.a + the core's client library link and run (what a Qt app links).
check-archive-client-lib: all
	@printf '%s\n' '#include "ArchiveRpcClient.h"' '#include "Restore.h"' \
	  'int main(){ paras::client::Context c; paras::archiver::ArchiveRpcClient r(c, "X", 0.1);' \
	  ' paras::archiver::QueryResult q; std::string e; r.call("info", {}, q, e);' \
	  ' paras::archiver::restore(c, q.samples, paras::archiver::RestoreOptions()); return 0; }' > $(O)/archive_client_link.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(O)/archive_client_link.cpp $(LIB_DIR)/libParasArchiveClient.a \
	    $(PARAS)/lib/$(TARGET)/libparas-client.a $(PARAS)/lib/$(TARGET)/libparas-core.a $(PARAS_CORE_LDLIBS) -o $(O)/archive_client_link
	@./$(O)/archive_client_link && echo "check-archive-client-lib: libParasArchiveClient.a + libparas-client.a link and run"
# Throughput benchmark (not part of make test).
TESTPROD += ArchiverBench
ArchiverBench_SRCS = test/ArchiverBench.cpp $(ARCHIVER_SRCS)
ArchiverBench_SYS_LIBS = $(STORAGE_LIBS)
archiver-bench: testbin
	python3 $(TOP)/tests/archiver_bench.py $(TESTBIN)/ArchiverBench $(TESTBIN)/CAPVAServerDemo $(CORE_DBD) $(BENCH_ARGS)
archiver-info:
	@echo "ARCHIVER_DB_POSTGRES  = $(ARCHIVER_DB_POSTGRES)   (PostgreSQL backend, no library needed)"
	@echo "ARCHIVER_DB_REDIS     = $(ARCHIVER_DB_REDIS)   (Redis backend, no library needed)"
	@echo "ARCHIVER_MONGO        = $(ARCHIVER_MONGO)$(if $(ARCHIVER_MONGO_FOUND), (found by $(ARCHIVER_MONGO_FOUND)), (no driver found))"
	@echo "ARCHIVER_MONGO_PREFIX = $(ARCHIVER_MONGO_PREFIX)"
	@echo "ARCHIVER_HDF5         = $(ARCHIVER_HDF5)$(if $(ARCHIVER_HDF5_FOUND), (found by $(ARCHIVER_HDF5_FOUND)), (no HDF5 found: hybrid storage unavailable))"
	@echo "compile flags         = $(ARCHIVER_MONGO_STD) $(ARCHIVER_MONGO_CFLAGS) $(ARCHIVER_HDF5_CFLAGS)"
	@echo "link flags            = $(STORAGE_LIBS)"
.PHONY: $(TEST_TARGETS) test-archiver-load test-archiver-mongo test-archiver-hdf5 check-archiver-mongo \
        check-archiver-hdf5 check-masar-viewer archiver-bench archiver-info

include $(TOP)/configure/RULES_APP
