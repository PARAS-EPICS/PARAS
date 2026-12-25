# SPDX-License-Identifier: LicenseRef-PARAS
# TIFRLinac: LINAC master control station on the PARAS native client.
QT += core gui widgets

# ParasQt libraries from lib/, PARAS from configure/RELEASE.pri, program to bin/
PARASQT_LIBS = ParasQtLinac ParasQtCore
include(../../configure/APP.pri)
INCLUDEPATH += .

CONFIG += c++11
TARGET = TIFRLinac
TEMPLATE = app

HEADERS += tifrconfig.h tifrwidgets.h tifrwindow.h
SOURCES += main.cpp tifrconfig.cpp tifrwidgets.cpp tifrwindow.cpp
RESOURCES += tifrlinac.qrc

DISTFILES += tifrlinac.ini README.md

# 'make install' (Linux): binary + tifrlinac.ini beside it, desktop entry and
# PARAS icons in the hicolor theme.  Default PREFIX=/usr/local; qmake PREFIX=$HOME/.local
unix {
    isEmpty(PREFIX): PREFIX = /usr/local
    target.path = $$PREFIX/bin
    ini.files = tifrlinac.ini
    ini.path = $$PREFIX/bin
    desktop.files = tifrlinac.desktop
    desktop.path = $$PREFIX/share/applications
    INSTALLS += target ini desktop
    icon16.path = $$PREFIX/share/icons/hicolor/16x16/apps
    icon16.extra = install -D -m 644 $$PWD/IMAGES/paras-icon-16.png $(INSTALL_ROOT)$$PREFIX/share/icons/hicolor/16x16/apps/tifrlinac.png
    icon32.path = $$PREFIX/share/icons/hicolor/32x32/apps
    icon32.extra = install -D -m 644 $$PWD/IMAGES/paras-icon-32.png $(INSTALL_ROOT)$$PREFIX/share/icons/hicolor/32x32/apps/tifrlinac.png
    icon48.path = $$PREFIX/share/icons/hicolor/48x48/apps
    icon48.extra = install -D -m 644 $$PWD/IMAGES/paras-icon-48.png $(INSTALL_ROOT)$$PREFIX/share/icons/hicolor/48x48/apps/tifrlinac.png
    icon64.path = $$PREFIX/share/icons/hicolor/64x64/apps
    icon64.extra = install -D -m 644 $$PWD/IMAGES/paras-icon-64.png $(INSTALL_ROOT)$$PREFIX/share/icons/hicolor/64x64/apps/tifrlinac.png
    icon128.path = $$PREFIX/share/icons/hicolor/128x128/apps
    icon128.extra = install -D -m 644 $$PWD/IMAGES/paras-icon-128.png $(INSTALL_ROOT)$$PREFIX/share/icons/hicolor/128x128/apps/tifrlinac.png
    icon256.path = $$PREFIX/share/icons/hicolor/256x256/apps
    icon256.extra = install -D -m 644 $$PWD/IMAGES/paras-icon-256.png $(INSTALL_ROOT)$$PREFIX/share/icons/hicolor/256x256/apps/tifrlinac.png
    INSTALLS += icon16 icon32 icon48 icon64 icon128 icon256
}
