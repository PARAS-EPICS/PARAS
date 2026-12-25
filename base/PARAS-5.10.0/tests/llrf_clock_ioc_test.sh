#!/bin/bash
# SPDX-License-Identifier: LicenseRef-PARAS
# llrf-clock end to end (make test-llrf-clock-ioc): paras-ioc with the ZCU216
# CLK104 example on the sim backend, driven over pvAccess.
set -e
BUILD=${1:-build/LINUX}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
EX=$ROOT/examples/hal/zcu216-llrf-clock
WORK=$(mktemp -d)
trap 'kill $IOC_PID 2>/dev/null || true; rm -rf "$WORK"' EXIT
fail() { echo "FAIL: $*"; [ -f "$WORK/ioc.log" ] && sed 's/^/  ioc| /' "$WORK/ioc.log"; exit 1; }
BIN=$ROOT/$BUILD
export EPICS_PVA_SERVER_PORT=15185 EPICS_PVA_BROADCAST_PORT=15186
export EPICS_PVA_ADDR_LIST="127.0.0.1:15186" EPICS_PVA_AUTO_ADDR_LIST=NO
get() { $BIN/paras-pvget "$1" | awk '{print $4}'; }
gets() { $BIN/paras-pvget "$1" | cut -c32- | cut -d' ' -f3-; }
num() { awk -v a="$(get "$1")" -v b="$2" 'BEGIN{exit !(a-b<1e-6 && b-a<1e-6)}'; }
put() { $BIN/paras-pvput "$1" "$2" >/dev/null || fail "put $1 $2"; }
state() {   # wait for STATE
    for i in $(seq 1 60); do v=$(get C:STATE); [ "$v" = "$1" ] && return 0; sleep 0.1; done
    fail "STATE = $v, expected $1 ($(gets C:STATUS))"
}
start_ioc() {
    ( printf 'dbior driver\n'; sleep 30 ) | $BIN/paras-ioc -b "$1" -m "P=C:,DRV=llrf" "$EX/db/llrf-clock.db" > "$WORK/ioc.log" 2>&1 &
    IOC_PID=$!
    for i in $(seq 1 50); do grep -q "llrf (llrf-clock)" "$WORK/ioc.log" && return 0; sleep 0.1; done
    fail "IOC did not start"
}

# Bench plan from the on-board 10 MHz at start.
start_ioc "$EX/board-sim.hal"
state READY
[ "$(gets C:PLAN_NAME)" = "bench" ] || fail "PLAN_NAME"
num C:ADC_FS 2000 || fail "ADC_FS $(get C:ADC_FS)"
num C:DAC_FS 6400 || fail "DAC_FS"
for p in REF_OK LMK_LOCK LMX_ADC_LOCK LMX_DAC_LOCK; do [ "$(get C:$p)" = "Yes" ] || fail "$p"; done
[ "$(get C:ADC0_STATE)" = "15" ] && [ "$(get C:DAC3_STATE)" = "15" ] || fail "tiles"
grep -q "llrf-clock llrf: READY" "$WORK/ioc.log" || fail "dbior driver report"
echo "start: bench plan READY, all locked, tiles running"

# Rules: only MODE OFF; EXT_REF_DIST needs the rework.
# A refused write completes the put; the output record carries a WRITE alarm.
put C:MODE 1; $BIN/paras-pvget C:MODE | grep -q "MAJOR" || fail "MODE OPEN_LOOP: no WRITE alarm"
put C:CLK_SOURCE 2; $BIN/paras-pvget C:CLK_SOURCE | grep -q "rework" || fail "EXT_REF_DIST: no alarm message"
[ "$(get C:MODE_RBV)" = "OFF" ] && [ "$(get C:CLK_SOURCE_RBV)" = "INTERNAL" ] || fail "rejected writes changed values"
echo "rules: MODE and stock-board sources enforced"
kill $IOC_PID; wait $IOC_PID 2>/dev/null || true

# RF of 325 MHz into CLKin1: a 650 MHz plan cannot lock, the 325 one does.
sed 's/^sim.clkin1_mhz .*/sim.clkin1_mhz = 325/' "$EX/board-sim.hal" > "$WORK/rf325.hal"
start_ioc "$WORK/rf325.hal"
state FAULT                                       # bench needs 10 MHz: PLL1 unlocked
[ "$(get C:REF_OK)" = "No" ] || fail "REF_OK with the wrong reference"
$BIN/paras-pvget C:STATE | grep -q MAJOR || fail "FAULT alarm"
put C:LOCK_TIMEOUT_MS 100
put C:CLK_SOURCE 1; put C:CLK_PLAN 3; put C:CLK_APPLY 1
state FAULT
case "$(gets C:STATUS)" in *reference*) ;; *) fail "STATUS names the reference: $(gets C:STATUS)";; esac
put C:CLK_PLAN 2; put C:CLK_APPLY 1
state READY
[ "$(gets C:PLAN_NAME)" = "rf325" ] || fail "rf325"
num C:REF 325 || fail "REF $(get C:REF)"
num C:ADC_FS 2275 && num C:DAC_FS 6500 || fail "rf325 rates"
$BIN/paras-pvget C:STATE | grep -q MAJOR && fail "alarm not cleared"
[ "$(get C:APPLIES)" = "1" ] && [ "$(get C:FAULTS)" = "2" ] || fail "counters $(get C:APPLIES)/$(get C:FAULTS)"
echo "re-plan in OFF: rf650 refused by the lock check, rf325 READY at 2275/6500 MS/s"
kill $IOC_PID; wait $IOC_PID 2>/dev/null || true
echo "llrf-clock IOC test: PASSED"
