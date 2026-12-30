# SPDX-License-Identifier: LicenseRef-PARAS
# LlrfControl GUI test: drives the real window against the llrfsim soft IOC.
QT += core gui widgets

PARASQT_LIBS = ParasQtLinac ParasQtCore
include(../../configure/APP.pri)

TEMPLATE = app
TARGET = llrfcontrol_guitest
# Tests/bin, not bin/: tools/deploy.sh ships every program in bin/
DESTDIR = $$APPS_TOP/Tests/bin
CONFIG += c++11
APP = ../../Apps/LlrfControl
INCLUDEPATH += . $$APP
DEFINES += LLRFCONTROL_CONFIG_DIR=\\\"$$clean_path($$PWD/$$APP/config)\\\"
HEADERS += $$APP/llrfconfig.h $$APP/llrfwindow.h $$APP/pvcells.h $$APP/waveformplot.h
SOURCES += llrfcontrol_guitest.cpp $$APP/llrfconfig.cpp $$APP/llrfwindow.cpp $$APP/pvcells.cpp $$APP/waveformplot.cpp
RESOURCES += $$APP/llrfcontrol.qrc
DEFINES += PARAS_PVGET=\\\"$$PARAS/bin/LINUX/paras-pvget\\\"
