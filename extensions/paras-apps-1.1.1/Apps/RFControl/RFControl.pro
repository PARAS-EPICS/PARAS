# SPDX-License-Identifier: LicenseRef-PARAS
# RFControl on ParasQt: the LINAC RF control application, using the PARAS
# native client (PVA / CA) instead of QEFramework and EPICS Base libraries.
QT += core gui widgets

# ParasQt libraries from lib/, PARAS from configure/RELEASE.pri, program to bin/
PARASQT_LIBS = ParasQtLinac ParasQtCore
include(../../configure/APP.pri)
INCLUDEPATH += .

CONFIG += c++11
TARGET = RFControl
TEMPLATE = app

SOURCES += main.cpp mainwindow.cpp
HEADERS += mainwindow.h
FORMS += mainwindow.ui
RESOURCES += application.qrc

# Order matters for static libraries: Linac uses Core, Core uses the client.

DISTFILES += config/Settings.ini config/*.csv config/Database/*.ini

unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target
