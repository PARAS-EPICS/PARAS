# SPDX-License-Identifier: LicenseRef-PARAS
TEMPLATE = app
TARGET = MasarViewer
CONFIG += c++17
QT += core gui widgets

# ParasQt libraries from lib/, PARAS from configure/RELEASE.pri, program to bin/
PARASQT_LIBS = ParasQtCore
include(../../configure/APP.pri)
INCLUDEPATH += .

# MASAR Viewer on the PARAS archive service (paras-archive-service).
# Needs, from the PARAS tree:
#     make OS=LINUX PARAS_CONFIG=config/ca_pva.config client-lib archive-client-lib

HEADERS += MasarWindow.h
SOURCES += main.cpp MasarWindow.cpp

# The archive client comes from the paras-archiver project (its own TOP):
#   qmake PARAS_ARCHIVER=/path/to/paras-archiver   (default: next to the core)
# paras-archiver's pri names the PARAS core PARAS_ROOT.
PARAS_ROOT = $$PARAS
INCLUDEPATH += $$PARAS/include/paras/IOC
include($$PARAS_ARCHIVER/tools/masar/qt/paras_archive_client.pri)
