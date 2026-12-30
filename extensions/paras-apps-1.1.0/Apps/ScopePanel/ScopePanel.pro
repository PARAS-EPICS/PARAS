# SPDX-License-Identifier: LicenseRef-PARAS
# ScopePanel: the GUI of the scope IOC (asyn's testAsynPortDriver ported to PARAS).
QT += core gui widgets
# ParasQt libraries from lib/, PARAS from configure/RELEASE.pri, program to bin/
PARASQT_LIBS = ParasQtCore
include(../../configure/APP.pri)
INCLUDEPATH += .
CONFIG += c++11
TARGET = ScopePanel
TEMPLATE = app
HEADERS += scopepanel.h scopeview.h
SOURCES += main.cpp scopepanel.cpp scopeview.cpp
