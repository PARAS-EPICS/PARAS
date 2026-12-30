# SPDX-License-Identifier: LicenseRef-PARAS
TEMPLATE = app
TARGET = PVBindingDemo
CONFIG += c++11
QT += core gui widgets

# ParasQt libraries from lib/, PARAS from configure/RELEASE.pri, program to bin/
PARASQT_LIBS = ParasQtCore
include(../../configure/APP.pri)
INCLUDEPATH += .

SOURCES += main.cpp
HEADERS += ../../ParasQt/Core/ParasPVManager.h ../../ParasQt/Core/ParasPVBinding.h \
    ../../ParasQt/Widgets/ParasPVLabel.h ../../ParasQt/Widgets/ParasPVLineEdit.h
