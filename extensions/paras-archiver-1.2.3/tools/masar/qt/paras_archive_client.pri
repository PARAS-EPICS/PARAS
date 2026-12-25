# SPDX-License-Identifier: LicenseRef-PARAS
# PARAS archive client for Qt MASAR / snapshot GUIs (ParasArchiveClient).
#
# Needs this archiver TOP built (make: lib/LINUX/libParasArchiveClient.a) and
# PARAS_ROOT set to the PARAS core. The PARAS client library is added by the
# including project (paras-apps: configure/APP.pri; its MasarViewer.pro sets
# PARAS_ROOT = $$PARAS).
ARCHIVER_TOP = $$clean_path($$PWD/../../..)
isEmpty(PARAS_ROOT): error("set PARAS_ROOT to the PARAS core before including paras_archive_client.pri")
PARAS_ARCHIVE_CLIENT_LIB = $$ARCHIVER_TOP/lib/LINUX/libParasArchiveClient.a
!exists($$PARAS_ARCHIVE_CLIENT_LIB) {
    error("$$PARAS_ARCHIVE_CLIENT_LIB not found. In $$ARCHIVER_TOP run: make")
}
INCLUDEPATH += $$PWD $$ARCHIVER_TOP/ArchiverApp/src $$ARCHIVER_TOP/ArchiverApp/src/DBLayer \
    $$ARCHIVER_TOP/ArchiverApp/src/Retrieval $$PARAS_ROOT/Client $$PARAS_ROOT/IOC $$PARAS_ROOT/build/LINUX/generated \
    $$PARAS_ROOT/include/paras/Client $$PARAS_ROOT/include/paras/IOC
HEADERS += $$PWD/ParasArchiveClient.h
SOURCES += $$PWD/ParasArchiveClient.cpp
# Before the client library (it uses the client).
LIBS = $$PARAS_ARCHIVE_CLIENT_LIB $$LIBS
PRE_TARGETDEPS += $$PARAS_ARCHIVE_CLIENT_LIB
