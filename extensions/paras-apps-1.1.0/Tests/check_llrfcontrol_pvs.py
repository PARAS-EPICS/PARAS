#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""check_llrfcontrol_pvs.py: are the PVs LlrfControl uses there?

    python3 check_llrfcontrol_pvs.py [--config DIR] [--sim] [--bin DIR]

Reads the app's config (llrfcontrol.ini + llrf_table.csv, same rules as the
app: [pvmap] names first, else <cavity prefix><signal>) and reads every PV
with paras-pvget. Lamps, toggles and menus must be enums, graphs arrays.
Use it again after you put real PV names in [pvmap].

--sim  also checks the soft IOC (sims/iocBoot/iocllrfsim)'s behaviour (RF on -> lock, pickup rotator
       100 deg off -> unlock, back -> lock) on every cavity. Only for demo/.
--bin  where paras-pvget/paras-pvput are (default: PATH, then $PARAS/bin/LINUX).
Python 3.6+.
"""
import argparse
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load(config):
    ini = os.path.join(config, "llrfcontrol.ini") if os.path.isdir(config) else config
    cfg = {"protocol": "pva", "cavities": [], "rows": [], "sliders": [], "plots": [],
           "time_step": "", "refs": {}, "sources": {}, "pvmap": {}}
    table = "llrf_table.csv"
    configure = []
    section = ""
    with open(ini) as f:
        for raw in f:
            line = raw.split("#", 1)[0].strip()
            if not line:
                continue
            if line.startswith("[") and line.endswith("]"):
                section = line[1:-1].strip().lower()
                continue
            key, _, value = line.partition("=")
            key, value = key.strip(), value.strip()
            if section == "window" and key == "protocol":
                cfg["protocol"] = value
            elif section == "cavities":
                title, _, prefix = value.partition("|")
                cfg["cavities"].append((key, title.strip(), prefix.strip()))
            elif section == "table" and key == "file":
                table = value
            elif section == "configure":
                configure.append(value)
            elif section == "sliders":
                if key in ("windows", "follow_selection", "range"):
                    continue
                p = [x.strip() for x in value.split("|")]
                cfg["sliders"].append((key, p[1] if len(p) > 1 and p[1] else ""))
            elif section == "plots":
                if key == "time_step":
                    cfg["time_step"] = value
                elif key.startswith("reference."):
                    cfg["refs"][key[10:]] = value
                elif key.startswith("source."):
                    cfg["sources"][key[7:]] = value
                else:
                    cfg["plots"].append(key)
            elif section == "pvmap":
                cfg["pvmap"][key] = value
    for f in [table] + configure:
        csv = f if os.path.isabs(f) else os.path.join(os.path.dirname(ini), f)
        with open(csv) as fh:
            for raw in fh:
                line = raw.strip()
                if not line or line.startswith("#"):
                    continue
                p = [x.strip() for x in line.split(",")]
                opts = (p[5] if len(p) > 5 else "").split()
                rbv = ""
                for o in opts:
                    if o == "rbv":
                        rbv = p[2] + "_RBV"
                    elif o.startswith("rbv="):
                        rbv = o[4:]
                cfg["rows"].append({"section": p[0], "label": p[1], "signal": p[2], "kind": p[3], "rbv": rbv})
    return cfg


def pv_name(cfg, cav, signal):
    key, _, prefix = cav
    name = cfg["pvmap"].get(key + "." + signal, prefix + signal)
    if "://" not in name and cfg["protocol"]:
        name = cfg["protocol"] + "://" + name
    return name


def bare(name):
    return name.split("://", 1)[1] if "://" in name else name


def number(text):
    try:
        float(text)
        return True
    except ValueError:
        return False


def run(tool, *args):
    r = subprocess.run([tool] + list(args), stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       universal_newlines=True)
    return r.stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default=os.path.join(HERE, "..", "Apps", "LlrfControl", "config"))
    ap.add_argument("--sim", action="store_true")
    ap.add_argument("--bin", default="")
    a = ap.parse_args()
    bindir = a.bin or ("" if shutil.which("paras-pvget") else
                       os.path.join(os.environ.get("PARAS", ""), "bin", "LINUX"))
    get = os.path.join(bindir, "paras-pvget") if bindir else "paras-pvget"
    put = os.path.join(bindir, "paras-pvput") if bindir else "paras-pvput"
    cfg = load(a.config)

    # every PV, with what the app needs from it
    need = []
    for cav in cfg["cavities"]:
        for r in cfg["rows"]:
            kind = {"toggle": "enum", "led": "enum", "menu": "enum", "button": "enum",
                    "set": "number"}.get(r["kind"], "scalar")
            need.append((cav, r["signal"], kind))
            if r["rbv"]:
                need.append((cav, r["rbv"], kind))
        for s, process in cfg["sliders"]:
            need.append((cav, s, "number"))
            if process:
                need.append((cav, process, "number"))
        for s in cfg["sources"].values():
            need.append((cav, s, "enum"))
        for p in cfg["plots"]:
            need.append((cav, p, "array"))
        if cfg["time_step"]:
            need.append((cav, cfg["time_step"], "number"))
        for r in cfg["refs"].values():
            need.append((cav, r, "number"))
    seen, ok, bad = set(), 0, []
    for cav, signal, kind in need:
        name = pv_name(cfg, cav, signal)
        if name in seen:
            continue
        seen.add(name)
        if name.startswith("ca://"):
            out = run(get.replace("pvget", "caget"), bare(name))
        else:
            out = run(get, bare(name))
        f = out.split()
        if len(f) > 1 and f[1] == "<undefined>":       # never processed: no time stamp
            f = [f[0], "", ""] + f[2:]
        if "not connected" in out or len(f) < 4:
            bad.append("%-32s not connected" % bare(name))
            continue
        val = f[3]
        isnum = number(val)
        if kind == "enum" and isnum:
            bad.append("%-32s should be an enum (bi/bo/mbbo), got %s" % (bare(name), val))
        elif kind == "array" and not (isnum and len(f) > 5):
            bad.append("%-32s should be an array (waveform), got %s" % (bare(name), " ".join(f[3:6])))
        elif kind == "number" and not isnum:
            bad.append("%-32s should be a number, got %s" % (bare(name), val))
        else:
            ok += 1
    print("PVs: %d/%d answer with the right type" % (ok, len(seen)))
    for b in bad:
        print("  FAIL " + b)
    fails = len(bad)

    if a.sim:
        def val(cav, sig):
            out = run(get, bare(pv_name(cfg, cav, sig))).split()
            rest = out[2:] if len(out) > 1 and out[1] == "<undefined>" else out[3:]
            if "STATE" in rest:
                rest = rest[:rest.index("STATE")]
            return " ".join(rest) if rest else "?"

        def check(what, cond, detail):
            nonlocal fails
            print("%s %s: %s" % ("PASS" if cond else "FAIL", what, detail))
            fails += 0 if cond else 1

        # the soft IOC (demo/): site record names; loop phase = PH_ROT_IP + PH_ROT_OP - cal
        for cav in cfg["cavities"]:
            name = lambda s: bare(pv_name(cfg, cav, s))
            rot = float(val(cav, "PH_ROT_IP"))
            run(put, name("RF_ON"), "1")
            time.sleep(2.5)
            check(cav[0] + " RF on -> locked", val(cav, "AMP_LOCK") == "AMP LOCKED" and val(cav, "PHASE_LOCK") == "PHASE LOCKED",
                  "%s, %s" % (val(cav, "AMP_LOCK"), val(cav, "PHASE_LOCK")))
            run(put, name("PH_ROT_IP"), str(rot + 100))
            time.sleep(2.5)
            check(cav[0] + " pickup rotator +100 deg -> unlocked", val(cav, "AMP_LOCK") == "AMP NOT LOCKED",
                  val(cav, "AMP_LOCK"))
            run(put, name("PH_ROT_IP"), str(rot))
            time.sleep(2.5)
            check(cav[0] + " rotator back -> locked", val(cav, "AMP_LOCK") == "AMP LOCKED", val(cav, "AMP_LOCK"))
            run(put, name("RF_ON"), "0")
    print("ALL PASS" if fails == 0 else "SOME FAIL (%d)" % fails)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
