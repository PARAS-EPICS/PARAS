# SPDX-License-Identifier: LicenseRef-PARAS
TEMPLATE = app
TARGET = SteererPanel
CONFIG += c++11
QT += core gui widgets

# ParasQt libraries from lib/, PARAS from configure/RELEASE.pri, program to bin/
PARASQT_LIBS = ParasQtCore
include(../../configure/APP.pri)
INCLUDEPATH += .


HEADERS += AxisPanel.h SteererWindow.h
SOURCES += main.cpp AxisPanel.cpp SteererWindow.cpp

DISTFILES += steerer.ini steerer-soft.ini
