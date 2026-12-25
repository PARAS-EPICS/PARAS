# SPDX-License-Identifier: LicenseRef-PARAS
# Example support module, built against an installed PARAS-FRAMEWORK:
#   export PKG_CONFIG_PATH=<prefix>/lib/pkgconfig
#   make            -> libsinegen.a
CXX      ?= g++
CXXFLAGS ?= -O2 -g -Wall
PARAS_CFLAGS := $(shell pkg-config --cflags paras-framework)

libsinegen.a: SineGen.o
	$(AR) rcs $@ $^

SineGen.o: SineGen.cpp
	$(CXX) $(CXXFLAGS) $(PARAS_CFLAGS) -c $< -o $@

clean:
	rm -f *.o *.a
.PHONY: clean
