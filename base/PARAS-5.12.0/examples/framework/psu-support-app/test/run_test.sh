#!/bin/sh
# SPDX-License-Identifier: LicenseRef-PARAS
# End-to-end test: simulator + psuIoc, checked with the PARAS client tools
# (paras-caget/caput/pvget from the framework's bin directory).
set -e
cd "$(dirname "$0")/.."
BIN=$(pkg-config --variable=prefix paras-framework)/bin
P1=19101; P2=19102
export EPICS_PVA_SERVER_PORT=25075 EPICS_PVA_BROADCAST_PORT=25076 EPICS_CA_SERVER_PORT=25064
export EPICS_PVA_ADDR_LIST="127.0.0.1:25076" EPICS_PVA_AUTO_ADDR_LIST=NO
export EPICS_CA_ADDR_LIST="127.0.0.1:25064" EPICS_CA_AUTO_ADDR_LIST=NO
LOG=$(mktemp -d)
python3 sim/psu_sim.py $P1 $P2 > "$LOG/sim.log" 2>&1 & SIM=$!
cleanup() { kill $IOC $SIM 2>/dev/null || true; rm -rf "$LOG"; }
trap cleanup EXIT
sleep 0.5
DB=psuSupport/db/psu.db
psuIoc/psuIoc --port PS1=127.0.0.1:$P1,100 --port PS2=127.0.0.1:$P2,100 --no-shell \
    -m "P=T:PS1:,PORT=PS1" $DB -m "P=T:PS2:,PORT=PS2,IMAX=50" $DB > "$LOG/ioc.log" 2>&1 & IOC=$!
sleep 1.5
fail() { echo "FAIL: $*"; sed 's/^/  ioc| /' "$LOG/ioc.log"; exit 1; }
val() { "$BIN/$1" -t "$2"; }

case "$(val paras-caget T:PS1:IDN)" in PARAS-SIM,PSU-100,SN$P1*) ;; *) fail "IDN: $(val paras-caget T:PS1:IDN)";; esac
"$BIN/paras-caput" T:PS1:CURR:SP 10 >/dev/null
"$BIN/paras-caput" T:PS1:OUT:SP 1 >/dev/null
sleep 1.3
[ "$(val paras-caget T:PS1:OUT:RB)" = "On" ] || fail "OUT:RB $(val paras-caget T:PS1:OUT:RB)"
i=$(val paras-pvget T:PS1:CURR:RB); v=$(val paras-pvget T:PS1:VOLT:RB); w=$(val paras-caget T:PS1:POWER)
awk -v i="$i" -v v="$v" -v w="$w" 'BEGIN{exit !(i>9.99 && i<10.01 && v>2.49 && v<2.51 && w>24.9 && w<25.1)}' \
    || fail "readbacks I=$i V=$v P=$w (want 10 A, 2.5 V, 25 W)"
[ "$(val paras-caget T:PS2:CURR:RB)" = "0" ] || fail "PS2 independent: $(val paras-caget T:PS2:CURR:RB)"
"$BIN/paras-caput" T:PS2:CURR:SP 80 >/dev/null 2>&1 || true            # above DRVH=50 (IMAX macro)
sp=$(val paras-caget T:PS2:CURR:SP:RB)
[ "$sp" = "50" ] || fail "DRVH from macro: PS2 setpoint $sp, want 50"
echo "PASS readbacks, outputs, I/O Intr, built-in calc, macros, two supplies"

kill $SIM; wait $SIM 2>/dev/null || true
sleep 2.5
"$BIN/paras-pvget" -a T:PS1:CURR:RB | grep -q INVALID || fail "no INVALID alarm after the device was lost: $("$BIN/paras-pvget" -a T:PS1:CURR:RB)"
echo "PASS device lost -> INVALID/COMM alarm"
python3 sim/psu_sim.py $P1 $P2 > "$LOG/sim.log" 2>&1 & SIM=$!
sleep 2.5
"$BIN/paras-pvget" -a T:PS1:CURR:RB | grep -q INVALID && fail "alarm not cleared after reconnect"
echo "PASS reconnect clears the alarm"
echo "PASS: psu-support-app"
