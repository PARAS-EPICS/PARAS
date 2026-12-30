#!/bin/sh
# SPDX-License-Identifier: LicenseRef-PARAS
# Checks the bpm IOC (iocBoot/iocbpm/st.cmd) over PVA and CA.
#   start the IOC, then:  sh test/bpm-test.sh   (PARAS tools on PATH)
# Exit status 0 when every check passes.
P=${P:-LINAC:BPM01}
S=${S:-LINAC:BPM90}
fails=0

# field NAME of the PVA structure of a PV, e.g. bpm.x or alarm.severity
get() { paras-pvget -j "$1" | sed 's/^[^ ]* //' | python3 -c "
import json,sys
d=json.load(sys.stdin)
for k in sys.argv[1].split('.'): d=d[k]
print(d)" "$2"; }

check() {  # description, python expression over v
    if python3 -c "import sys; v=sys.argv[1]; sys.exit(0 if ($3) else 1)" "$2"; then
        echo "PASS  $1  ($2)"
    else
        echo "FAIL  $1  ($2)"; fails=$((fails+1))
    fi
}

put() { paras-pvput "$1" "$2" > /dev/null && sleep 0.4; }

check "structure has bpm.sum"   "$(get $P bpm.sum)"         "float(v) > 30000"
check "centred beam: |X| < 0.2" "$(get $P bpm.x)"           "abs(float(v)) < 0.2"
put $P:SIM:X 1.5
check "SIM:X 1.5 -> X"          "$(get $P bpm.x)"           "abs(float(v)-1.5) < 0.2"
check "inside window: no alarm" "$(get $P alarm.severity)"  "v == '0'"
put $P:SIM:X 2.5
check "outside XLIM: MINOR"     "$(get $P alarm.severity)"  "v == '1'"
put $P:SIM:X 4.5
check "beyond HIHI: MAJOR HIHI" "$(get $P alarm.message)"   "v == 'HIHI'"
put $P:SIM:X 0
check "back: alarm clears"      "$(get $P alarm.severity)"  "v == '0'"
put $P:SIM:I 500
check "no beam: valid false"    "$(get $P bpm.valid)"       "v == 'False'"
check "no beam: MAJOR"          "$(get $P alarm.severity)"  "v == '2'"
put $P:SIM:I 40000
check "beam back: valid"        "$(get $P bpm.valid)"       "v == 'True'"
put $P:SIM:FAULT 1
check "fault: INVALID"          "$(get $P alarm.severity)"  "v == '3'"
check "fault: CA STAT COMM"     "$(paras-caget $P.STAT | awk '{print $2}')" "v == 'COMM'"
check "fault: MS into :SUM"     "$(paras-caget $P:SUM.SEVR | awk '{print $2}')" "v == 'INVALID'"
put $P:SIM:FAULT 0
check "fault cleared"           "$(get $P alarm.severity)"  "v == '0'"
check ":SUM alarm cleared"      "$(paras-caget $P:SUM.SEVR | awk '{print $2}')" "v == 'NO_ALARM'"
check "CA reads X (VAL)"        "$(paras-caget $P | awk '{print $2}')" "abs(float(v)) < 0.2"
check "CA reads EGU"            "$(paras-caget $P.EGU | awk '{print $2}')" "v == 'mm'"
check "put to the bpm refused"  "$(paras-pvput $P 1 > /dev/null 2>&1; echo $?)" "v != '0'"
n=$(timeout 2.05 paras-pvmonitor $P | wc -l)
check "about 10 updates/s"      "$n"                        "18 <= int(v) <= 22"

# Soft Channel: A=11000 B=10000 C=9000 D=10000 -> X=Y=0.5, Q=0, SUM=40000
for b in A:11000 B:10000 C:9000 D:10000; do paras-caput $S:${b%%:*} ${b##*:} > /dev/null; done
sleep 0.2
check "soft: X = 0.5"           "$(get $S bpm.x)"           "abs(float(v)-0.5) < 1e-9"
check "soft: Y = 0.5"           "$(get $S bpm.y)"           "abs(float(v)-0.5) < 1e-9"
check "soft: SUM = 40000"       "$(get $S bpm.sum)"         "float(v) == 40000"

echo "$fails failure(s)"
[ $fails -eq 0 ]
