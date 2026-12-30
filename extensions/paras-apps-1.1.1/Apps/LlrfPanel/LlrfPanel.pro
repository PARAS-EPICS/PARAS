# SPDX-License-Identifier: LicenseRef-PARAS
# LlrfPanel: an operator panel for one LLRF cavity (the tutorial's llrf IOC).
QT += core gui widgets

# ParasQt libraries from lib/, PARAS from configure/RELEASE.pri, program to bin/
PARASQT_LIBS = ParasQtCore
include(../../configure/APP.pri)
INCLUDEPATH += .

CONFIG += c++11
TARGET = LlrfPanel
TEMPLATE = app

HEADERS += llrfpanel.h waveformview.h
SOURCES += main.cpp llrfpanel.cpp waveformview.cpp

