#!/bin/bash
# SPDX-License-Identifier: LicenseRef-PARAS
# HAL + DTYP "Driver" end to end (make test-hal-ioc): paras-ioc with the
# BZ10V2 AXI DMA example on the sim backend, driven over pvAccess.
set -e
BUILD=${1:-build/LINUX}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
EX=$ROOT/examples/hal/bz10v2-axidma
WORK=$(mktemp -d)
trap 'kill $IOC_PID 2>/dev/null || true; rm -rf "$WORK"' EXIT
fail() { echo "FAIL: $*"; [ -f "$WORK/ioc.log" ] && sed 's/^/  ioc| /' "$WORK/ioc.log"; exit 1; }
BIN=$ROOT/$BUILD
export EPICS_PVA_SERVER_PORT=15175 EPICS_PVA_BROADCAST_PORT=15176
export EPICS_PVA_ADDR_LIST="127.0.0.1:15176" EPICS_PVA_AUTO_ADDR_LIST=NO
# pvget prints: NAME DATE TIME VALUE [alarm message SEVERITY]
get() { $BIN/paras-pvget "$1" | awk '{print $4}'; }
gets() { $BIN/paras-pvget "$1" | cut -c32- | cut -d' ' -f3-; }   # string values, alarm text included
put() { $BIN/paras-pvput "$1" "$2" >/dev/null || fail "put $1 $2"; }
waitfor() {   # PV, minimum value
    for i in $(seq 1 50); do
        v=$(get "$1"); [ -n "$v" ] && [ "$v" -ge "$2" ] 2>/dev/null && return 0; sleep 0.1
    done
    fail "$1 = $v, expected >= $2"
}
start_ioc() {   # board file
    ( printf 'dbior driver\n'; sleep 30 ) | $BIN/paras-ioc -b "$1" -m "P=T:,DRV=dma0" "$EX/db/axidma.db" > "$WORK/ioc.log" 2>&1 &
    IOC_PID=$!
    for i in $(seq 1 50); do grep -q "STATUS  *string" "$WORK/ioc.log" && return 0; sleep 0.1; done
    fail "IOC did not start"
}

start_ioc "$EX/board-sim.hal"
[ "$(get T:MODE)" = "interrupt" ] || fail "MODE"
# Drivers start from a task after record init (DrvStart): wait for it.
for i in $(seq 1 50); do [ "$(gets T:STATUS)" = "idle" ] && break; sleep 0.1; done
[ "$(get T:MAX_LENGTH)" = "4095" ] || fail "MAX_LENGTH"
[ "$(gets T:STATUS)" = "idle" ] || fail "STATUS before a transfer"
grep -q "axidma0.*xlnx,axi-dma-7.1" "$WORK/ioc.log" || fail "dbior driver shows the board"

put T:PATTERN 2; put T:LENGTH 3000; put T:START 1
waitfor T:TRANSFERS 1
[ "$(get T:DATA_ERRORS)" = "0" ] || fail "DATA_ERRORS"
[ "$(get T:RX_BYTES)" = "12000" ] || fail "RX_BYTES"
[ "$(gets T:STATUS)" = "ok" ] || fail "STATUS after a transfer"
[ "$(get T:LENGTH_RBV)" = "3000" ] || fail "LENGTH_RBV"
[ "$(get T:PATTERN_RBV)" = "PRBS" ] || fail "PATTERN_RBV"
n=$($BIN/paras-pvget T:RX | awk '{print $4}')
[ "$n" = "3000" ] || fail "RX waveform has $n elements"
waitfor T:IRQ_S2MM 1
echo "single transfer over PVA: ok (3000 words, PRBS, interrupts)"

put T:PERIOD_MS 0; put T:CONTINUOUS 1
waitfor T:TRANSFERS 50
put T:CONTINUOUS 0
sleep 0.3
[ "$(get T:TOTAL_DATA_ERRORS)" = "0" ] || fail "errors in continuous mode"
[ "$(get T:DMA_ERRORS)" = "0" ] || fail "DMA errors in continuous mode"
echo "continuous: $(get T:TRANSFERS) transfers, $(get T:MBPS) MB/s, no errors"

put T:RESET 1
sleep 0.3
[ "$(get T:TRANSFERS)" = "0" ] || fail "RESET clears the counters"
kill $IOC_PID; wait $IOC_PID 2>/dev/null || true

# Faults injected by the board file: corrupted data, then a stalled S2MM.
sed 's/^# sim.fault .*/sim.fault = corrupt:1/' "$EX/board-sim.hal" > "$WORK/corrupt.hal"
start_ioc "$WORK/corrupt.hal"
put T:START 1; waitfor T:TRANSFERS 1
[ "$(get T:DATA_ERRORS)" = "1" ] || fail "corrupt: DATA_ERRORS"
$BIN/paras-pvget T:DATA_ERRORS | grep -q "MAJOR" || fail "corrupt: DATA_ERRORS alarm"
[ "$(gets T:STATUS)" = "data error" ] || fail "corrupt: STATUS"
put T:START 1; waitfor T:TRANSFERS 2
[ "$(get T:DATA_ERRORS)" = "0" ] || fail "corrupt: one transfer only"
[ "$(get T:TOTAL_DATA_ERRORS)" = "1" ] || fail "corrupt: TOTAL_DATA_ERRORS"
kill $IOC_PID; wait $IOC_PID 2>/dev/null || true

sed 's/^# sim.fault .*/sim.fault = stall:1/' "$EX/board-sim.hal" > "$WORK/stall.hal"
start_ioc "$WORK/stall.hal"
put T:TIMEOUT_MS 100; put T:START 1; waitfor T:TIMEOUTS 1
case "$(gets T:STATUS)" in timeout*) ;; *) fail "stall: STATUS";; esac
put T:START 1; waitfor T:TRANSFERS 1
[ "$(get T:DATA_ERRORS)" = "0" ] || fail "stall: recovery (FIFO drained)"
kill $IOC_PID; wait $IOC_PID 2>/dev/null || true
echo "faults: data corruption counted, stalled transfer timed out and recovered"

# A link to a driver that does not exist stops the IOC at start.
printf 'record(longin, "X") {\n field(DTYP, "Driver")\n field(INP, "@nodrv TRANSFERS")\n}\n' > "$WORK/bad.db"
rc=0; timeout 5 $BIN/paras-ioc --no-shell -b "$EX/board-sim.hal" "$WORK/bad.db" > "$WORK/ioc.log" 2>&1 || rc=$?
[ $rc -ne 0 ] && [ $rc -ne 124 ] || fail "bad driver link accepted (rc $rc)"
grep -q "no driver 'nodrv'" "$WORK/ioc.log" || fail "bad driver link message"
echo "PASS: HAL + DTYP Driver end to end"
