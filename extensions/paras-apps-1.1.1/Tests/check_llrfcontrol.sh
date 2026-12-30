#!/bin/sh
# SPDX-License-Identifier: LicenseRef-PARAS
# Compile check of the LlrfControl App on a host without Qt: against
# Tests/qtstub (Qt's signatures, nothing implemented). Not a build: build with
# qmake against Qt to run the window.
#   Tests/check_llrfcontrol.sh [PARAS]        (default: PARAS from configure/RELEASE.pri)
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
R=${1:-$(sed -n 's/^[[:space:]]*PARAS[[:space:]]*=[[:space:]]*//p' "$HERE/configure/RELEASE.local.pri" "$HERE/configure/RELEASE.pri" 2>/dev/null | head -1)}
[ -f "$R/include/paras/Client/ParasClient.h" ] || { echo "usage: $0 PARAS  (no PARAS client headers in '$R')"; exit 2; }
I="$R/include/paras"
CXX=${CXX:-g++}
for f in Apps/LlrfControl/main.cpp Apps/LlrfControl/llrfconfig.cpp Apps/LlrfControl/llrfwindow.cpp Apps/LlrfControl/pvcells.cpp Apps/LlrfControl/waveformplot.cpp; do
    $CXX -std=c++11 -fsyntax-only -Wall -Wextra -Wno-unused-parameter \
        -I"$HERE/Tests/qtstub" -I"$HERE/ParasQt/Core" -I"$HERE/ParasQt/Widgets" -I"$HERE/ParasQt/Linac" -I"$HERE/Apps/LlrfControl" \
        -DOSAL_TARGET_OS=OSAL_OS_LINUX -DPARAS_OS_LINUX -I"$R/include/os/LINUX" -I"$R/include" -I"$I" -I"$I/Client" -I"$I/OSAL" -I"$I/Core" -I"$I/PVA" -I"$I/CA" "$HERE/$f"
    echo "  ok  $f"
done
echo "check_llrfcontrol: PASS (compiled against the Qt stub)"
