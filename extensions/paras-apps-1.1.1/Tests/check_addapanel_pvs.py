#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""check_addapanel_pvs.py: are the PVs AddaPanel uses there, and do they act
the way the panel uses them?

    python3 check_addapanel_pvs.py [PREFIX] [--bin DIR]

Run it against the adda IOC (iocs/adda) with the loop off. It reads every PV
in AddaPanel::pvNames(), then does what the panel's buttons and fields do:
Loop On, a setpoint, and watches the trace (1000 points) reach it; a KP the
driver refuses, whose WRITE alarm message the panel shows; Reset timing;
Loop Off. --bin: where paras-pvget/paras-pvput are (default: PATH, then
$PARAS/bin/LINUX). Python 3.6+.
"""
import json
import os
import shutil
import subprocess
import sys
import time

NAMES = ["LOOP", "SP", "KP", "KI", "PV", "OUT", "ERR", "PERIOD", "JITTER", "CYCLES", "OVERRUNS",
         "STATS_RESET", "TRACE", "DAC_RBV"]                         # = AddaPanel::pvNames()

argv = sys.argv[1:]
bindir = None
if "--bin" in argv:
    k = argv.index("--bin")
    bindir = argv[k + 1] if k + 1 < len(argv) else None
    del argv[k:k + 2]
prefix = argv[0] if argv else "adda:"


def tool(name):
    if bindir:
        return os.path.join(bindir, name)
    return shutil.which(name) or os.path.join(os.environ.get("PARAS", "/opt/paras"), "bin", "LINUX", name)


def run(*a):
    return subprocess.run(list(a), stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          universal_newlines=True).stdout


def getj(name):
    """value and alarm of one PV, from paras-pvget -j (the last JSON line)."""
    out = run(tool("paras-pvget"), "-j", prefix + name)
    for line in reversed(out.splitlines()):
        if "{" in line:
            try:
                return json.loads(line[line.index("{"):])
            except ValueError:
                pass
    return {}


ok = True


def check(name, cond, detail):
    global ok
    ok &= bool(cond)
    print(("PASS " if cond else "FAIL ") + name + ": " + detail)


missing = [n for n in NAMES if "not connected" in run(tool("paras-pvget"), prefix + n)]
check("every PV the panel uses", not missing, "%d of %d connected%s" % (
    len(NAMES) - len(missing), len(NAMES), (", missing " + " ".join(missing)) if missing else ""))

trace = getj("TRACE").get("value", [])
check("trace is an array", len(trace) == 1000, "%d points" % len(trace))

run(tool("paras-pvput"), prefix + "SP", "4000")                     # the Setpoint field
run(tool("paras-pvput"), prefix + "LOOP", "1")                      # Loop On
time.sleep(2.0)
loop = getj("LOOP").get("value", {})
trace = getj("TRACE").get("value", [])
last = trace[-1] if trace else float("nan")
check("Loop On", isinstance(loop, dict) and loop.get("index") == 1, "LOOP %s" % loop.get("index") if isinstance(loop, dict) else loop)
check("trace reaches the setpoint", abs(last - 4000) < 150, "newest point %.0f, SP 4000" % last)

run(tool("paras-pvput"), prefix + "KP", "-1")                       # a value the driver refuses
time.sleep(0.5)
alarm = getj("KP").get("alarm", {})
check("refusal shown as a WRITE alarm", alarm.get("severity", 0) > 0 and alarm.get("message", "").startswith("WRITE"),
      "KP alarm: %s" % alarm.get("message", "none"))
run(tool("paras-pvput"), prefix + "KP", "0.5")                      # back to a good value
time.sleep(0.3)
alarm = getj("KP").get("alarm", {})
check("good value clears it", alarm.get("severity", 1) == 0, "KP alarm: %s" % alarm.get("message", "?"))

run(tool("paras-pvput"), prefix + "STATS_RESET", "1")               # Reset timing
time.sleep(0.5)
cycles = getj("CYCLES").get("value", -1)
check("Reset timing", 0 <= cycles < 1000, "CYCLES %s, 0.5 s after the reset" % cycles)

run(tool("paras-pvput"), prefix + "LOOP", "0")                      # Loop Off
time.sleep(0.3)
loop = getj("LOOP").get("value", {})
check("Loop Off", isinstance(loop, dict) and loop.get("index") == 0, "LOOP %s" % loop.get("index") if isinstance(loop, dict) else loop)
print("check_addapanel_pvs: " + ("PASS" if ok else "FAIL"))
sys.exit(0 if ok else 1)
