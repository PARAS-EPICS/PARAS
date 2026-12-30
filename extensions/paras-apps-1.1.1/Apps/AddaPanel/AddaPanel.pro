# SPDX-License-Identifier: LicenseRef-PARAS
# AddaPanel: the operator panel of the adda IOC's control loop (iocs/adda).
QT += core gui widgets
# ParasQt libraries from lib/, PARAS from configure/RELEASE.pri, program to bin/
PARASQT_LIBS = ParasQtCore
include(../../configure/APP.pri)
INCLUDEPATH += .
CONFIG += c++11
TARGET = AddaPanel
TEMPLATE = app
HEADERS += addapanel.h trendview.h
SOURCES += main.cpp addapanel.cpp trendview.cpp
