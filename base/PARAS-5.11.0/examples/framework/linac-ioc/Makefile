# SPDX-License-Identifier: LicenseRef-PARAS
# Example IOC application, built against an installed PARAS-FRAMEWORK and the
# sinegen support module:
#   export PKG_CONFIG_PATH=<prefix>/lib/pkgconfig
#   make -C ../sinegen-module && make
CXX      ?= g++
CXXFLAGS ?= -O2 -g -Wall
SINEGEN  ?= ../sinegen-module
PARAS_CFLAGS := $(shell pkg-config --cflags paras-framework)
PARAS_LIBS   := $(shell pkg-config --libs paras-framework)

linac-ioc: main.o $(SINEGEN)/libsinegen.a
	$(CXX) -o $@ main.o $(SINEGEN)/libsinegen.a $(PARAS_LIBS)

main.o: main.cpp
	$(CXX) $(CXXFLAGS) $(PARAS_CFLAGS) -c $< -o $@

clean:
	rm -f *.o linac-ioc
.PHONY: clean
