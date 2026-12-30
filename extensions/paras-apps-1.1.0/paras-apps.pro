# SPDX-License-Identifier: LicenseRef-PARAS
# paras-apps: the ParasQt libraries and the PARAS Qt applications.
#   1. configure/RELEASE.pri: PARAS = <PARAS tree or install>
#   2. mkdir build && cd build && qmake ../paras-apps.pro && make -j"$(nproc)"
# Libraries go to lib/, programs to bin/ (next to this file, whatever the build folder).
# Deploy to machines without Qt: tools/deploy.sh (see README).
include(configure/CONFIG.pri)
TEMPLATE = subdirs
message("paras-apps on PARAS $$PARAS_VERSION ($$PARAS_PROTOCOLS) at $$PARAS")

SUBDIRS += core linac
core.file  = ParasQt/Core/ParasQtCore.pro
linac.file = ParasQt/Linac/ParasQtLinac.pro
linac.depends = core

# Examples of the library
SUBDIRS += PVBindingDemo MultiKeyDemo
PVBindingDemo.file = Examples/PVBindingDemo/PVBindingDemo.pro
MultiKeyDemo.file  = Examples/MultiKeyDemo/MultiKeyDemo.pro
PVBindingDemo.depends = core
MultiKeyDemo.depends  = core

# Applications
APPS = RFControl RFControlOperator RunManager LlrfPanel LlrfControl SteererPanel TIFRLinac ScopePanel AddaPanel LEHIPA
exists($$PARAS_ARCHIVER/lib/LINUX/libParasArchiveClient.a) {
    APPS += MasarViewer
} else {
    message("MasarViewer left out: $$PARAS_ARCHIVER/lib/LINUX/libParasArchiveClient.a not found (set PARAS_ARCHIVER in configure/RELEASE.pri and build paras-archiver)")
}
# LEHIPA needs TableWidget::pageCount(), pageTitle() and pageChanged(), in
# ParasQt/Linac/Table/tablewidget.h since paras-apps 1.1.0.
for(a, APPS) {
    SUBDIRS += $$a
    $${a}.file = Apps/$$a/$${a}.pro
    $${a}.depends = core linac
}

# Tests (need the soft IOCs; see Tests/README.md): qmake ../paras-apps.pro CONFIG+=tests
tests {
    SUBDIRS += LlrfControlGui
    LlrfControlGui.file = Tests/LlrfControlGui/LlrfControlGui.pro
    LlrfControlGui.depends = core linac
}
