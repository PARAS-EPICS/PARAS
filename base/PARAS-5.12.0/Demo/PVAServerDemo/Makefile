# SPDX-License-Identifier: LicenseRef-PARAS
PROJECT_ROOT := $(abspath ../..)
DEMO_ROOT := $(abspath .)

CXX ?= g++
CC ?= gcc

OSAL_DEFINES = -DOSAL_TARGET_OS=OSAL_OS_LINUX

CXXFLAGS += -g -O2 -std=c++11
CPPFLAGS += -I$(PROJECT_ROOT) -I$(PROJECT_ROOT)/OSAL
LDFLAGS += -pthread

SOURCES = \
    main.cpp \
    PVAServerDemo.cpp \
    PVALogDemo.cpp \
    $(PROJECT_ROOT)/BufferReader.cpp \
    $(PROJECT_ROOT)/BufferWriter.cpp \
    $(PROJECT_ROOT)/BitSet.cpp \
    $(PROJECT_ROOT)/DBParser.cpp \
    $(PROJECT_ROOT)/NTScalarType.cpp \
    $(PROJECT_ROOT)/PVABeacon.cpp \
    $(PROJECT_ROOT)/PVAConnection.cpp \
    $(PROJECT_ROOT)/PVAUDP.cpp \
    $(PROJECT_ROOT)/PVASearchRequest.cpp \
    $(PROJECT_ROOT)/PVASearchResponse.cpp \
    $(PROJECT_ROOT)/PVASearchServer.cpp \
    $(PROJECT_ROOT)/PVDatabase.cpp \
    $(PROJECT_ROOT)/PVRecordFactory.cpp \
    $(PROJECT_ROOT)/PVValue.cpp \
    $(PROJECT_ROOT)/PVValueConverter.cpp \
    $(PROJECT_ROOT)/Serialization.cpp \
    $(PROJECT_ROOT)/TypeDef.cpp \
    $(PROJECT_ROOT)/OSAL/Linux/OSALSocketLinux.cpp \
    $(PROJECT_ROOT)/OSAL/Linux/OSALTaskLinux.cpp \
    $(PROJECT_ROOT)/OSAL/Linux/OSALMutexLinux.cpp

OBJECTS = $(SOURCES:.cpp=.o)
TARGET = PVAServerDemo

.PHONY: all clean run

all: $(TARGET)

$(TARGET): $(OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^

%.o: %.cpp
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) $(OSAL_DEFINES) -c -o $@ $<

run: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(TARGET) $(OBJECTS)
