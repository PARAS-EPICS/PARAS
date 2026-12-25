# SPDX-License-Identifier: LicenseRef-PARAS
# Included by the ParasQt libraries: static, built into lib/.
include($$PWD/CONFIG.pri)
TEMPLATE = lib
CONFIG += staticlib c++11
INCLUDEPATH += $$PARASQT_INCLUDES
DESTDIR = $$APPS_LIB
