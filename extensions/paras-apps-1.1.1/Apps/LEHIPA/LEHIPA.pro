# SPDX-License-Identifier: LicenseRef-PARAS
# LEHIPA operator console on ParasQt (PARAS native client, PVA / CA).
QT += core gui widgets

# ParasQt libraries from lib/, PARAS from configure/RELEASE.pri, program to bin/
PARASQT_LIBS = ParasQtLinac ParasQtCore
include(../../configure/APP.pri)
INCLUDEPATH += .

CONFIG += c++11
TARGET = LEHIPA
TEMPLATE = app

SOURCES += main.cpp lehipawindow.cpp
HEADERS += lehipawindow.h
RESOURCES += lehipa.qrc

# Order matters for static libraries: Linac uses Core, Core uses the client.

DISTFILES += config/Settings.ini config/*.csv config/Database/*.ini
