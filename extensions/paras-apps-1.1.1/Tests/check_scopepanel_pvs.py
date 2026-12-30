#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""check_scopepanel_pvs.py: are the PVs ScopePanel uses there, and do they act
the way the panel uses them?

    python3 check_scopepanel_pvs.py [PREFIX] [--bin DIR]

Run it against the scope IOC (docs/examples/paras-asyn-port-demo). It reads
every PV in ScopePanel::pvNames() with paras-pvget, checks that the two
menus are enums with their states (the combo boxes show them), writes a menu
by its state number (as the combo box does), and checks that the trace is a
1000-point array. --bin: where paras-pvget/paras-pvput/paras-pvinfo are
(default: PATH, then $PARAS/bin/LINUX). Python 3.6+.
"""
import os
import shutil
import subprocess
import sys
import time

NAMES = ["Run", "Run_RBV", "TimePerDivSelect", "TimePerDiv_RBV", "VoltsPerDivSelect", "VoltsPerDiv_RBV",
         "VoltOffset", "TriggerDelay", "NoiseAmplitude", "UpdateTime", "UpdateTime_RBV", "Waveform_RBV",
         "MinValue_RBV", "MaxValue_RBV", "MeanValue_RBV"]           # = ScopePanel::pvNames()

argv = sys.argv[1:]
bindir = None
if "--bin" in argv:
    k = argv.index("--bin")
    bindir = argv[k + 1] if k + 1 < len(argv) else None
    del argv[k:k + 2]
prefix = argv[0] if argv else "testAPD:scope1:"


def tool(name):
    if bindir:
        return os.path.join(bindir, name)
    return shutil.which(name) or os.path.join(os.environ.get("PARAS", "/opt/paras"), "bin", "LINUX", name)


def run(*a):
    return subprocess.run(list(a), stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          universal_newlines=True).stdout


ok = True


def check(name, cond, detail):
    global ok
    ok &= bool(cond)
    print(("PASS " if cond else "FAIL ") + name + ": " + detail)


missing = [n for n in NAMES if "not connected" in run(tool("paras-pvget"), prefix + n)]
check("every PV the panel uses", not missing, "%d of %d connected%s" % (
    len(NAMES) - len(missing), len(NAMES), (", missing " + " ".join(missing)) if missing else ""))

for menu in ("TimePerDivSelect", "VoltsPerDivSelect"):
    info = run(tool("paras-pvinfo"), prefix + menu)
    check(menu + " is a menu", "enum_t" in info and "choices" in info, "an enum, so the combo box gets its states")

run(tool("paras-pvput"), prefix + "VoltsPerDivSelect", "5")         # state 5, as the combo box writes it
time.sleep(0.5)
state = run(tool("paras-pvget"), prefix + "VoltsPerDivSelect").split()
vdiv = run(tool("paras-pvget"), prefix + "VoltsPerDiv_RBV").split()
check("menu written by state number", state[-2:] == ["0.5", "V"] and vdiv[-1] == "0.5",
      "state 5 -> %s, VoltsPerDiv_RBV %s" % (" ".join(state[3:]), vdiv[-1]))

w = run(tool("paras-pvget"), prefix + "Waveform_RBV").split()
n = w[3] if len(w) > 3 and w[3].isdigit() else "?"
check("trace is an array", n == "1000", "%s points" % n)
print("check_scopepanel_pvs: " + ("PASS" if ok else "FAIL"))
sys.exit(0 if ok else 1)
