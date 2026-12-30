# SPDX-License-Identifier: LicenseRef-PARAS
# RunManager: the console of the PARAS RunManager (paras-sequencer seqApp).
QT += core gui widgets network

# ParasQt libraries from lib/, PARAS from configure/RELEASE.pri, program to bin/
PARASQT_LIBS = ParasQtCore
include(../../configure/APP.pri)
INCLUDEPATH += .

CONFIG += c++11
TARGET = RunManager
TEMPLATE = app

HEADERS += runconfig.h runwindow.h
SOURCES += main.cpp runconfig.cpp runwindow.cpp

DISTFILES += runmanager.ini runmanager-demo.ini README.md

# 'make install' (Linux): binary + runmanager.ini beside it. qmake PREFIX=$HOME/.local
unix {
    isEmpty(PREFIX): PREFIX = /usr/local
    target.path = $$PREFIX/bin
    ini.files = runmanager.ini
    ini.path = $$PREFIX/bin
    INSTALLS += target ini
}
