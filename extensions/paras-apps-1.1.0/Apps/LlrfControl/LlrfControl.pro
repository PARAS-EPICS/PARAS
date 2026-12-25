# SPDX-License-Identifier: LicenseRef-PARAS
# LlrfControl: LLRF control for RFQ, SB, DTL1&2 and DTL3&4 (table, graphs,
# phase-rotator sliders). Soft IOC to test it: demo/ (README.md).
QT += core gui widgets

# ParasQt libraries from lib/, PARAS from configure/RELEASE.pri, program to bin/
PARASQT_LIBS = ParasQtLinac ParasQtCore
include(../../configure/APP.pri)
INCLUDEPATH += .

CONFIG += c++11
TARGET = LlrfControl
TEMPLATE = app

HEADERS += llrfconfig.h llrfwindow.h pvcells.h waveformplot.h
SOURCES += main.cpp llrfconfig.cpp llrfwindow.cpp pvcells.cpp waveformplot.cpp

RESOURCES += llrfcontrol.qrc

# The sliders are RFControl's (Linac/AnalogControl), so link the Linac library too.

# Operators' build: qmake CONFIG+=llrf_binary_only - reads only llrfcontrol.bin,
# no --pack/--list-pvs/--show-pv-names, no built-in config folder.
llrf_binary_only {
    DEFINES += LLRFCONTROL_BINARY_ONLY
} else {
    # Built-in default for the configuration: this source folder's config/.
    DEFINES += LLRFCONTROL_CONFIG_DIR=\\\"$$PWD/config\\\"
}
# Key that scrambles llrfcontrol.bin: qmake LLRF_CONFIG_KEY=<site key>. The
# build that packs and the build that reads must use the same key.
!isEmpty(LLRF_CONFIG_KEY): DEFINES += LLRFCONTROL_CONFIG_KEY=\\\"$$LLRF_CONFIG_KEY\\\"
