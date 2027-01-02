#!/bin/bash
# SPDX-License-Identifier: LicenseRef-PARAS
# PARAS-FRAMEWORK end-to-end test (make test-framework):
#  1. make install into a scratch prefix
#  2. build the example support module and application OUTSIDE the tree,
#     using only the installed headers/library through pkg-config
#  3. run the application and check its PVs over pvAccess and Channel Access
set -e
OS=${1:-LINUX}; CONFIG=${2:-config/ca_pva.config}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
WORK=$(mktemp -d); PREFIX=$WORK/prefix; OUT=$WORK/app
trap 'kill $IOC_PID 2>/dev/null || true; rm -rf "$WORK"' EXIT
fail() { echo "FAIL: $*"; [ -f "$OUT/ioc.log" ] && sed 's/^/  ioc| /' "$OUT/ioc.log"; exit 1; }

make -s -C "$ROOT" OS=$OS PARAS_CONFIG=$CONFIG install PREFIX=$PREFIX >/dev/null
export PKG_CONFIG_PATH=$PREFIX/lib/pkgconfig
pkg-config --exists paras-framework || fail "pkg-config paras-framework"
echo "installed PARAS-FRAMEWORK $(pkg-config --modversion paras-framework) ($(pkg-config --variable=protocols paras-framework))"

cp -r "$PREFIX/share/paras/examples/." "$OUT/"
make -s -C "$OUT/sinegen-module" >/dev/null || fail "module build"
make -s -C "$OUT/linac-ioc" >/dev/null || fail "application build"
echo "built sinegen module and linac-ioc outside the tree"

# Separate ports so a running IOC on this machine does not interfere.
export EPICS_PVA_SERVER_PORT=15075 EPICS_PVA_BROADCAST_PORT=15076 EPICS_CA_SERVER_PORT=15064
export EPICS_PVA_ADDR_LIST="127.0.0.1:15076" EPICS_PVA_AUTO_ADDR_LIST=NO
export EPICS_CA_ADDR_LIST="127.0.0.1:15064" EPICS_CA_AUTO_ADDR_LIST=NO
cd "$OUT/linac-ioc"
( printf 'linacInfo\n'; sleep 12 ) | ./linac-ioc > "$OUT/ioc.log" 2>&1 &
IOC_PID=$!
sleep 2
BIN=$PREFIX/bin
num() { awk '{print $NF}'; }

grep -q "linac-ioc on PARAS-FRAMEWORK" "$OUT/ioc.log" || fail "custom shell command"
a=$($BIN/paras-pvget LINAC:CAV1:SIG | num); sleep 0.7; b=$($BIN/paras-pvget LINAC:CAV1:SIG | num)
[ "$a" != "$b" ] || fail "module ai not changing ($a)"
amp=$($BIN/paras-caget LINAC:CAV2:AMP | num)
[ "$amp" = "4" ] || fail "macro AMP=4 on CAV2 (got $amp)"
$BIN/paras-caput LINAC:CAV1:AMP 0 >/dev/null
$BIN/paras-caput LINAC:CAV1:OFS 3.5 >/dev/null
sleep 1.2
sig=$($BIN/paras-pvget LINAC:CAV1:SIG | num)
awk -v s="$sig" 'BEGIN{exit !(s>3.49 && s<3.51)}' || fail "module ao write: SIG=$sig, expected 3.5"
sq=$($BIN/paras-caget LINAC:CAV1:SIG2 | num)
awk -v s="$sq" 'BEGIN{exit !(s>12.2 && s<12.3)}' || fail "built-in calc on module record: SIG2=$sq"
echo "PVA/CA checks passed: module ai/ao, macros, built-in calc, shell command"

$BIN/paras-ioc -h >/dev/null || fail "paras-ioc"

# The complete external project (module + IOC + simulator) runs its own test.
kill $IOC_PID 2>/dev/null || true
export PATH=$BIN:$PATH
make -s -C "$OUT/psu-support-app" >/dev/null || fail "psu-support-app build"
make -s -C "$OUT/psu-support-app" test || fail "psu-support-app test"
echo "PASS: PARAS-FRAMEWORK $(pkg-config --modversion paras-framework)"
