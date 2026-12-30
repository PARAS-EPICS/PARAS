#!/bin/sh
# SPDX-License-Identifier: LicenseRef-PARAS
# Compile-check AddaPanel against the Qt stub (no Qt needed):
#   Tests/check_addapanel.sh [PARAS]
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
R=${1:-$(sed -n 's/^[[:space:]]*PARAS[[:space:]]*=[[:space:]]*//p' "$HERE/configure/RELEASE.local.pri" "$HERE/configure/RELEASE.pri" 2>/dev/null | head -1)}
[ -f "$R/include/paras/Client/ParasClient.h" ] || { echo "usage: $0 PARAS  (no PARAS client headers in '$R')"; exit 2; }
I="$R/include/paras"
CXX=${CXX:-g++}
for f in Apps/AddaPanel/main.cpp Apps/AddaPanel/addapanel.cpp Apps/AddaPanel/trendview.cpp; do
    $CXX -std=c++11 -fsyntax-only -Wall -Wextra -Wno-unused-parameter \
        -I"$HERE/Tests/qtstub" -I"$HERE/ParasQt/Core" -I"$HERE/ParasQt/Widgets" -I"$HERE/Apps/AddaPanel" \
        -DOSAL_TARGET_OS=OSAL_OS_LINUX -DPARAS_OS_LINUX -I"$R/include/os/LINUX" -I"$R/include" -I"$I" -I"$I/Client" -I"$I/OSAL" -I"$I/Core" -I"$I/PVA" -I"$I/CA" "$HERE/$f"
    echo "  ok  $f"
done
echo "check_addapanel: PASS (compiled against the Qt stub)"
