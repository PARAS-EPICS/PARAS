#!/bin/bash
# SPDX-License-Identifier: LicenseRef-PARAS
#
# tools/deploy.sh - put built paras-apps programs, with the Qt libraries they
# use, into one folder that runs on a Linux machine with no Qt installed.
#
#   tools/deploy.sh [options] [App ...]        (default: every program in bin/)
#
#   -o DIR       deploy folder (default: deploy/ in the package)
#   -q QMAKE     qmake of the Qt the programs were built with
#                (default: qmake-qt5, then qmake)
#   --no-qt      do not bundle Qt; the target machine must have Qt 5 installed
#   --operator   LlrfControl: ship llrfcontrol.bin only, never the text config
#   --tar        also make DIR.tar.gz
#
# Result:
#   DIR/<App>/<App>        program, its configuration, and qt.conf
#   DIR/lib/               Qt libraries and the libraries they need
#   DIR/plugins/           Qt plugins (platforms, xcbglintegrations, imageformats, ...)
#   DIR/notices/           licence texts of everything bundled, and the list of files
#   DIR/README.txt         how to run, and the oldest glibc the bundle needs
#
# Each program finds DIR/lib through its RPATH ($ORIGIN/../lib, set at link time
# by configure/APP.pri) and DIR/plugins through the qt.conf beside it.
#
# Build and deploy on the OLDEST Linux the programs must run on: the bundle
# uses that machine's glibc, and newer machines run it, older ones do not.

set -euo pipefail

TOP=$(cd "$(dirname "$0")/.." && pwd)
OUT="$TOP/deploy"
QMAKE=""
BUNDLE_QT=1
OPERATOR=0
TAR=0
APPS=()

while [ $# -gt 0 ]; do
    case "$1" in
        -o) OUT=$2; shift 2 ;;
        -q) QMAKE=$2; shift 2 ;;
        --no-qt) BUNDLE_QT=0; shift ;;
        --operator) OPERATOR=1; shift ;;
        --tar) TAR=1; shift ;;
        -h|--help) sed -n '3,30p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        -*) echo "deploy.sh: unknown option $1" >&2; exit 2 ;;
        *) APPS+=("$1"); shift ;;
    esac
done
case "$OUT" in /*) ;; *) OUT="$PWD/$OUT" ;; esac

die() { echo "deploy.sh: $*" >&2; exit 1; }

if [ ${#APPS[@]} -eq 0 ]; then
    for f in "$TOP"/bin/*; do
        [ -f "$f" ] && [ -x "$f" ] && APPS+=("$(basename "$f")")
    done
fi
[ ${#APPS[@]} -gt 0 ] || die "nothing in $TOP/bin - build first (see README.md)"

if [ -z "$QMAKE" ]; then
    QMAKE=$(command -v qmake-qt5 || command -v qmake || true)
fi
PLUGIN_SRC=""
if [ $BUNDLE_QT = 1 ]; then
    [ -n "$QMAKE" ] || die "no qmake found; give the one the programs were built with: -q /path/to/qmake"
    PLUGIN_SRC=$("$QMAKE" -query QT_INSTALL_PLUGINS)
    [ -d "$PLUGIN_SRC/platforms" ] || die "no Qt platform plugins in $PLUGIN_SRC"
fi

# Libraries every Linux desktop has, or that must come from the machine itself
# (C library, compiler runtime, graphics drivers, X11 core, fonts, OpenSSL
# - so the machine's security updates apply - and system
# services). Bundling these breaks programs on other machines.
EXCLUDE='^(ld-linux.*|linux-vdso.*|libc|libm|libdl|libpthread|librt|libresolv|libutil|libnsl|libanl|libcrypt|libmvec|libstdc\+\+|libgcc_s|libGL|libGLX|libGLdispatch|libOpenGL|libEGL|libGLESv1_CM|libGLESv2|libdrm|libgbm|libwayland-.*|libX11|libX11-xcb|libxcb|libXau|libXdmcp|libXext|libXrender|libXi|libXfixes|libfontconfig|libfreetype|libexpat|libz|libuuid|libglib-2\.0|libgthread-2\.0|libgobject-2\.0|libgio-2\.0|libgmodule-2\.0|libdbus-1|libsystemd|libudev|libselinux|libmount|libblkid|libpcre|libffi|liblzma|libzstd|liblz4|libgcrypt|libgpg-error|libcap|libbz2|libbrotli.*|libasound|libpulse.*|libkrb5.*|libgssapi_krb5|libk5crypto|libcom_err|libkeyutils|libssl|libcrypto)\.so'

rm -rf "$OUT"
mkdir -p "$OUT/lib" "$OUT/notices"
BUNDLED="$OUT/notices/.bundled"; : > "$BUNDLED"

# bundle_deps FILE: copy every non-excluded library FILE needs into OUT/lib
bundle_deps() {
    local line name path
    while read -r line; do
        case "$line" in *"=> not found"*) die "$1 needs ${line%% *}, which is not installed here" ;; esac
        name=${line%% *}
        path=$(echo "$line" | sed -n 's/.*=> \(\/[^ ]*\) .*/\1/p')
        [ -n "$path" ] || continue
        echo "$name" | grep -Eq "$EXCLUDE" && continue
        [ -e "$OUT/lib/$name" ] && continue
        # copy the real file under the name the program asks for
        cp -L "$path" "$OUT/lib/$name"
        chmod 644 "$OUT/lib/$name"
        echo "$(readlink -f "$path") lib/$name" >> "$BUNDLED"
    done < <(ldd "$1")
}

copy_config() {    # app dest
    local a=$1 d=$2 src="$TOP/Apps/$1"
    case "$a" in
        LlrfControl)
            mkdir -p "$d/config"
            if [ $OPERATOR = 1 ]; then
                [ -f "$src/config/llrfcontrol.bin" ] || \
                    die "LlrfControl --operator: make config/llrfcontrol.bin first: bin/LlrfControl --pack Apps/LlrfControl/config"
                cp "$src/config/llrfcontrol.bin" "$d/config/"
            else
                cp "$src"/config/*.ini "$src"/config/*.csv "$d/config/"
                [ -f "$src/config/llrfcontrol.bin" ] && cp "$src/config/llrfcontrol.bin" "$d/config/"
            fi ;;
        RFControl)       cp -r "$src/config" "$d/" ;;
        RunManager)      cp "$src/runmanager.ini" "$d/" ;;
        SteererPanel)    cp "$src"/steerer*.ini "$d/" ;;
        TIFRLinac)       cp "$src/tifrlinac.ini" "$d/"; cp "$src/tifrlinac.desktop" "$d/" ;;
    esac
    # operators get no README describing --pack and the text configuration
    if [ -f "$src/README.md" ] && ! { [ $a = LlrfControl ] && [ $OPERATOR = 1 ]; }; then
        cp "$src/README.md" "$d/"
    fi
    return 0
}

for a in "${APPS[@]}"; do
    [ -x "$TOP/bin/$a" ] || die "$TOP/bin/$a not built"
    d="$OUT/$a"; mkdir -p "$d"
    cp "$TOP/bin/$a" "$d/"
    strip --strip-unneeded "$d/$a" 2>/dev/null || true
    if [ $a = LlrfControl ] && [ $OPERATOR = 1 ] && \
       ! grep -q "is not available in this build" "$d/$a"; then
        die "--operator needs the operator build of LlrfControl (the normal build still reads text configs):
    qmake ../paras-apps.pro CONFIG+=llrf_binary_only && make"
    fi
    if command -v patchelf >/dev/null; then
        patchelf --set-rpath '$ORIGIN/../lib' "$d/$a"
    fi
    readelf -d "$d/$a" | grep -Eq 'R(UN)?PATH.*\$ORIGIN/\.\./lib' || \
        die "$a has no \$ORIGIN/../lib RPATH - was it built with configure/APP.pri?"
    copy_config "$a" "$d"
    [ $BUNDLE_QT = 1 ] && printf '[Paths]\nPrefix = ..\nPlugins = plugins\n' > "$d/qt.conf"
    [ $BUNDLE_QT = 1 ] && bundle_deps "$d/$a"
    echo "  $a"
done

if [ $BUNDLE_QT = 1 ]; then
    for p in platforms xcbglintegrations imageformats iconengines platforminputcontexts; do
        [ -d "$PLUGIN_SRC/$p" ] || continue
        mkdir -p "$OUT/plugins/$p"
        for f in "$PLUGIN_SRC/$p"/*.so; do
            [ -e "$f" ] || continue
            # platforms: X11 (xcb) plus offscreen/minimal for tests; no wayland/eglfs/vnc
            if [ $p = platforms ]; then
                case "$(basename "$f")" in libqxcb.so|libqoffscreen.so|libqminimal.so) ;; *) continue ;; esac
            fi
            cp -L "$f" "$OUT/plugins/$p/"
            echo "$(readlink -f "$f") plugins/$p/$(basename "$f")" >> "$BUNDLED"
            bundle_deps "$f"
        done
    done
    # libraries pulled in by bundled libraries
    for f in "$OUT"/lib/*.so*; do bundle_deps "$f"; done
    for f in "$OUT"/lib/*.so*; do bundle_deps "$f"; done
    if command -v patchelf >/dev/null; then
        for f in "$OUT"/lib/*.so*; do patchelf --set-rpath '$ORIGIN' "$f"; done
        for f in "$OUT"/plugins/*/*.so; do patchelf --set-rpath '$ORIGIN/../../lib' "$f"; done
    fi
fi

# ---- licence notices: the package's own, then each bundled file's package
cp "$TOP/LICENSE" "$TOP/COPYRIGHT" "$OUT/notices/"
LIST="$OUT/notices/BUNDLED-FILES.txt"
{
    echo "Files in this folder that come from other packages, with the package they"
    echo "came from on the build machine. Their licence texts are in notices/<package>/."
    echo "Qt is used under the GNU LGPL version 3: the Qt libraries are separate shared"
    echo "files in lib/ and plugins/ and can be replaced by the user with compatible"
    echo "builds of their own. Qt source code: https://download.qt.io/archive/qt/"
    echo
} > "$LIST"
pkg_of() {
    if command -v rpm >/dev/null && rpm -qf "$1" >/dev/null 2>&1; then rpm -qf --qf '%{NAME} %{VERSION}-%{RELEASE}\n' "$1" | head -1
    elif command -v dpkg >/dev/null; then
        local p; p=$(dpkg -S "$1" 2>/dev/null | head -1 | cut -d: -f1) || true
        [ -n "$p" ] && echo "$p $(dpkg-query -W -f '${Version}' "$p" 2>/dev/null)" || echo "unknown -"
    else echo "unknown -"; fi
}
copy_licence() {   # package
    local p=$1 d="$OUT/notices/$1"
    [ -d "$d" ] && return 0
    mkdir -p "$d"
    if command -v rpm >/dev/null && rpm -q "$p" >/dev/null 2>&1; then
        rpm -qL "$p" 2>/dev/null | while read -r f; do [ -f "$f" ] && cp "$f" "$d/"; done
    fi
    [ -f "/usr/share/doc/$p/copyright" ] && cp "/usr/share/doc/$p/copyright" "$d/"
    for f in /usr/share/licenses/"$p"/*; do [ -f "$f" ] && cp "$f" "$d/"; done
    [ -n "$(ls -A "$d")" ] || echo "licence text not found on the build machine - add it by hand" > "$d/MISSING.txt"
}
sort -u -k2 "$BUNDLED" | while read -r real dest; do
    set -- $(pkg_of "$real")
    printf '%-60s %-28s %s\n' "$dest" "$1" "$2" >> "$LIST"
    [ "$1" != unknown ] && copy_licence "$1"
done
rm -f "$BUNDLED"

# The licence dialog behind the PARAS badge (ParasBranding) reads
# <app>/../notices/THIRD_PARTY_NOTICES.md and licenses/{LGPL,GPL}-3.0.txt.
mkdir -p "$OUT/notices/licenses"
find_text() {   # name of the text in paras-thirdparty, then fallbacks
    local f
    for f in ${PARAS_THIRDPARTY:+"$PARAS_THIRDPARTY/licenses/$1"} "$TOP/../paras-thirdparty/licenses/$1" "${@:2}"; do
        [ -f "$f" ] && { cp "$f" "$OUT/notices/licenses/$1"; return 0; }
    done
    echo "deploy.sh: warning: $1 not found; set PARAS_THIRDPARTY to paras-thirdparty" >&2
}
if [ $BUNDLE_QT = 1 ]; then
    find_text LGPL-3.0.txt /usr/share/common-licenses/LGPL-3 /usr/share/licenses/qt5-qtbase*/LICENSE.LGPL3* /usr/share/licenses/qt5-qtbase*/LGPL_EXCEPTION.txt
    find_text GPL-3.0.txt  /usr/share/common-licenses/GPL-3  /usr/share/licenses/qt5-qtbase*/LICENSE.GPL3*
fi
{
    echo "# Third-party notices"
    echo
    echo "PARAS Apps itself is under the PARAS licence (tab PARAS)."
    if [ $BUNDLE_QT = 1 ]; then
        echo "This folder also carries the Qt toolkit and the libraries Qt needs, copied"
        echo "unchanged from the build machine ($(. /etc/os-release 2>/dev/null; echo "${PRETTY_NAME:-Linux}"))."
        echo
        echo "- **Qt** is used under the GNU LGPL version 3 (tab *Qt (LGPL-3.0)*). The Qt"
        echo "  libraries are separate shared files in \`lib/\` and \`plugins/\`: you may"
        echo "  replace them with your own, for example modified, builds of the same Qt"
        echo "  version. Qt source code: <https://download.qt.io/archive/qt/>, or the"
        echo "  source package of the distribution named below."
        echo "- Every other bundled file, the package it came from and that package's"
        echo "  licence texts are listed below; the texts are in \`notices/<package>/\`."
        echo
        echo '```'
        tail -n +7 "$LIST"
        echo '```'
    else
        echo "Qt is not bundled: it comes from the target machine's Qt installation."
    fi
} > "$OUT/notices/THIRD_PARTY_NOTICES.md"

# ---- README with the glibc the bundle needs
GLIBC=$(for f in "$OUT"/*/* "$OUT"/lib/* "$OUT"/plugins/*/*; do
            [ -f "$f" ] && objdump -T "$f" 2>/dev/null | grep -o 'GLIBC_[0-9.]*'
        done | sort -u -V | tail -1)
{
    echo "PARAS Apps - deployed $(date -u +%Y-%m-%d) on $(. /etc/os-release 2>/dev/null; echo "${PRETTY_NAME:-$(uname -sr)}")"
    echo
    echo "Programs: ${APPS[*]}"
    echo "Needs:    Linux x86_64 with ${GLIBC:-glibc}, X11, fontconfig and fonts, OpenGL (Mesa or vendor)."
    [ $BUNDLE_QT = 1 ] && echo "Qt:       bundled in lib/ and plugins/ - nothing Qt needs installing." \
                       || echo "Qt:       NOT bundled - install Qt 5 (Core, Gui, Widgets) on the target."
    echo
    echo "Run a program from its own folder, e.g."
    echo "    cd LlrfControl && ./LlrfControl"
    echo "    cd RFControl && ./RFControl config"
    echo "Set EPICS_PVA_ADDR_LIST / EPICS_CA_ADDR_LIST for the IOCs as usual."
    echo "Check the bundle on a target:  QT_DEBUG_PLUGINS=1 ./LlrfControl   and   ldd ./LlrfControl"
} > "$OUT/README.txt"

echo "deployed to $OUT ($(du -sh "$OUT" | cut -f1)); needs ${GLIBC:-?}"
if [ $TAR = 1 ]; then
    tar -C "$(dirname "$OUT")" -czf "$OUT.tar.gz" "$(basename "$OUT")"
    echo "wrote $OUT.tar.gz"
fi
