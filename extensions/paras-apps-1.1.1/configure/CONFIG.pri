# SPDX-License-Identifier: LicenseRef-PARAS
# Included by every project of paras-apps: finds PARAS (configure/RELEASE.pri),
# checks its version, and sets the include paths and the PARAS client libraries.
APPS_TOP = $$clean_path($$PWD/..)
PARAS_MIN_VERSION = 5.6.4

# qmake PARAS=... wins over RELEASE.pri, which wins over the environment.
_paras_cmdline = $$PARAS
_archiver_cmdline = $$PARAS_ARCHIVER
include($$PWD/RELEASE.pri)
exists($$PWD/RELEASE.local.pri): include($$PWD/RELEASE.local.pri)
!isEmpty(_paras_cmdline): PARAS = $$_paras_cmdline
!isEmpty(_archiver_cmdline): PARAS_ARCHIVER = $$_archiver_cmdline
isEmpty(PARAS): PARAS = $$(PARAS)
isEmpty(PARAS): error("PARAS is not set: put PARAS = /path/to/PARAS in $$PWD/RELEASE.pri (or run qmake PARAS=...)")
PARAS = $$clean_path($$PARAS)
!exists($$PARAS/include/paras/Client/ParasClient.h)|!exists($$PARAS/lib/LINUX/libparas-client.a) {
    error("$$PARAS has no PARAS client (include/paras, lib/LINUX/libparas-client.a). In a PARAS source tree run: make OS=LINUX")
}
PARAS_VERSION = $$cat($$PARAS/VERSION)
!versionAtLeast(PARAS_VERSION, $$PARAS_MIN_VERSION) {
    error("$$PARAS is PARAS $$PARAS_VERSION; these Apps need PARAS $$PARAS_MIN_VERSION or later")
}
# Default: paras-archiver next to PARAS, else the newest paras-archiver-<version> there.
isEmpty(PARAS_ARCHIVER) {
    PARAS_ARCHIVER = $$clean_path($$PARAS/../paras-archiver)
    !exists($$PARAS_ARCHIVER/VERSION) {
        _archivers = $$files($$clean_path($$PARAS/..)/paras-archiver-[0-9]*)
        _archivers = $$sorted(_archivers)
        !isEmpty(_archivers): PARAS_ARCHIVER = $$clean_path($$last(_archivers))
    }
}

INCLUDEPATH += $$PARAS/include/os/LINUX $$PARAS/include $$PARAS/include/paras \
    $$PARAS/include/paras/Client $$PARAS/include/paras/CA $$PARAS/include/paras/PVA \
    $$PARAS/include/paras/OSAL $$PARAS/include/paras/Core
DEFINES += OSAL_TARGET_OS=OSAL_OS_LINUX PARAS_OS_LINUX
# The system libraries the PARAS libraries need depend on how PARAS was built
# (Secure PVA with OpenSSL adds -lssl -lcrypto): PARAS writes them to
# cfg/LINUX.mk (PARAS_CORE_LDLIBS), which application TOPs read too.
PARAS_SYS_LIBS = -pthread
PARAS_PROTOCOLS =
exists($$PARAS/cfg/LINUX.mk) {
    _paras_cfg = $$cat($$PARAS/cfg/LINUX.mk, lines)
    for(l, _paras_cfg) {
        contains(l, "^PARAS_CORE_LDLIBS.*") {
            _v = $$replace(l, "^PARAS_CORE_LDLIBS *:?= *", "")
            PARAS_SYS_LIBS = $$split(_v, " ")
        }
        contains(l, "^PARAS_CORE_PROTOCOLS.*"): PARAS_PROTOCOLS = $$replace(l, "^PARAS_CORE_PROTOCOLS *:?= *", "")
    }
} else {
    warning("$$PARAS/cfg/LINUX.mk not found: linking -pthread only (a PARAS with Secure PVA also needs -lssl -lcrypto)")
}
PARAS_CLIENT_LIBS = -Wl,--start-group $$PARAS/lib/LINUX/libparas-client.a \
    $$PARAS/lib/LINUX/libparas-core.a -Wl,--end-group $$PARAS_SYS_LIBS

# The ParasQt libraries (ParasQt/Core with Widgets, ParasQt/Linac) are built into lib/.
PARASQT_INCLUDES = $$APPS_TOP/ParasQt/Core $$APPS_TOP/ParasQt/Widgets $$APPS_TOP/ParasQt/Linac
APPS_LIB = $$APPS_TOP/lib
APPS_BIN = $$APPS_TOP/bin
