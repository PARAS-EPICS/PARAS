# SPDX-License-Identifier: LicenseRef-PARAS
# Included by every application of paras-apps, after it sets
#   PARASQT_LIBS = ParasQtLinac ParasQtCore    (the ParasQt libraries it uses)
# The program goes to bin/. It finds the libraries of lib/ next to bin/ first
# (run path $ORIGIN/../lib), so a deploy folder with Qt in lib/ needs no
# installed Qt (tools/deploy.sh).
include($$PWD/CONFIG.pri)
CONFIG += c++11
INCLUDEPATH += $$PARASQT_INCLUDES
DESTDIR = $$APPS_BIN
isEmpty(PARASQT_LIBS): PARASQT_LIBS = ParasQtCore
LIBS += -L$$APPS_LIB
for(l, PARASQT_LIBS) {
    LIBS += -l$$l
    PRE_TARGETDEPS += $$APPS_LIB/lib$${l}.a
}
LIBS += $$PARAS_CLIENT_LIBS
QMAKE_LFLAGS += -Wl,-u,parasqt_branding_anchor
# DT_RPATH (not RUNPATH), so Qt plugins loaded later also find lib/.
QMAKE_LFLAGS += -Wl,--disable-new-dtags "-Wl,-rpath,\\\$\$ORIGIN/../lib"
