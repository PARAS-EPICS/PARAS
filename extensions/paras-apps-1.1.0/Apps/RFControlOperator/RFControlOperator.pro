# SPDX-License-Identifier: LicenseRef-PARAS
TEMPLATE = app
TARGET = RFControlOperator
CONFIG += c++11
QT += core gui widgets

# ParasQt libraries from lib/, PARAS from configure/RELEASE.pri, program to bin/
PARASQT_LIBS = ParasQtCore
include(../../configure/APP.pri)
INCLUDEPATH += .

SOURCES += main.cpp

