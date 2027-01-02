# SPDX-License-Identifier: LicenseRef-PARAS
# psu-support-app: an external PARAS-FRAMEWORK project (support module + IOC),
# laid out like an EPICS application; it needs only an installed framework.
#
#   export PKG_CONFIG_PATH=<framework prefix>/lib/pkgconfig
#   make            build psuSupport/libpsuSupport.a and psuIoc/psuIoc
#   make test       run the simulator and the IOC, check the PVs
#   make clean
CXX      ?= g++
CXXFLAGS ?= -O2 -g -Wall -Wextra
PARAS_CFLAGS := $(shell pkg-config --cflags paras-framework)
PARAS_LIBS   := $(shell pkg-config --libs paras-framework)
ifeq ($(PARAS_CFLAGS),)
$(error PARAS-FRAMEWORK not found: export PKG_CONFIG_PATH=<prefix>/lib/pkgconfig)
endif

SUPPORT_LIB := psuSupport/libpsuSupport.a
SUPPORT_OBJ := psuSupport/src/PsuDevice.o psuSupport/src/devPsu.o
IOC         := psuIoc/psuIoc

all: $(IOC)

psuSupport/src/%.o: psuSupport/src/%.cpp psuSupport/src/PsuDevice.h
	$(CXX) $(CXXFLAGS) $(PARAS_CFLAGS) -c $< -o $@

$(SUPPORT_LIB): $(SUPPORT_OBJ)
	$(AR) rcs $@ $^

psuIoc/src/main.o: psuIoc/src/main.cpp psuSupport/src/PsuDevice.h
	$(CXX) $(CXXFLAGS) $(PARAS_CFLAGS) -IpsuSupport/src -c $< -o $@

$(IOC): psuIoc/src/main.o $(SUPPORT_LIB)
	$(CXX) -o $@ $^ $(PARAS_LIBS)

test: $(IOC)
	sh test/run_test.sh

clean:
	rm -f psuSupport/src/*.o $(SUPPORT_LIB) psuIoc/src/*.o $(IOC)

.PHONY: all test clean
