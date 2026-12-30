#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
LLRF clock-plan calculator for the ZCU216 + CLK104 (stock board).

For each plan in plans.ini it checks the rules of the design doc
("Universal RFSoC LLRF - Clock Plan and Driver Design (ZCU216)"):

  1. harmonic folding: fs/f_RF = p/q -> first harmonic on the carrier is p-1
  2. converter limits (ZU49DR: ADC 0.5-2.5 GS/s, DAC 0.5-9.85 GS/s)
  3. one SYSREF (< 10 MHz, from the LMK) that divides f_RF, both sample
     rates, the LMX reference and any fabric clocks given
  4. locked to the reference: LMK PLL1 locks the CLK104 160 MHz VCXO to the
     reference on CLKin1 (the machine RF, or 10 MHz on the bench)

and, for the plans that pass, writes the LMK04828 and LMX2594 register
tables by changing only the fields that differ from the working bench
tables (bench_clk104.py): PLL1 R/N, SYSREF divider, LMX R/N/channel
divider and the fields that follow from them. Everything else (outputs,
formats, PLL2, VCO 3000 MHz, 250 MHz LMX reference) stays as on the bench.

Self-test: the "bench" plan must give the bench tables bit for bit.

  python3 llrf_plan.py                     # report + tables for plans.ini
  python3 llrf_plan.py --header out.h      # also write the C tables
  python3 llrf_plan.py --selftest          # bench reproduction only
"""

import argparse
import configparser
import os
import sys
from fractions import Fraction as F
from math import gcd

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bench_clk104 as bench  # noqa: E402

MHZ = F(10**6)

# ---- stock CLK104 as programmed on the bench --------------------------------
VCXO = 160 * MHZ                   # LMK04828 OSCin (CLK104 VCXO)
LMK_VCO = 3000 * MHZ               # PLL2: 160/4 x 3 x 25, VCO1 (2920-3080 MHz)
LMX_REF = LMK_VCO / 12             # DCLK divider 12 -> 250 MHz to both LMX2594
PLL1_PFD_BENCH = F(80000)          # bench PLL1 phase detector (10 MHz/125)
CLKIN_MAX = 750 * MHZ              # LMK04828 CLKin max (datasheet; check board)
PLL1_RN_MAX = 16383
SYSREF_DIV_MIN, SYSREF_DIV_MAX = 8, 8191
SYSREF_MAX = 10 * MHZ              # plans: strictly below (design rule 3)

ADC_RANGE = (500 * MHZ, 2500 * MHZ)
DAC_RANGE = (500 * MHZ, F(9850) * MHZ)

LMX_VCO = (7500 * MHZ, 15000 * MHZ)
LMX_PFD_MAX = 400 * MHZ            # integer mode
LMX_CHDIV = [2, 4, 6, 8, 12, 16, 24, 32, 48, 64, 72, 96, 128, 192, 256, 384, 512, 768]


def fgcd(a, b):
    """gcd of two non-negative rationals."""
    a, b = F(a), F(b)
    return F(gcd(a.numerator * b.denominator, b.numerator * a.denominator),
             a.denominator * b.denominator)


def mhz(x):
    v = float(F(x) / MHZ)
    return ("%.6f" % v).rstrip("0").rstrip(".")


def divides(small, big):
    q = F(big) / F(small)
    return q.denominator == 1


# ---- planning ---------------------------------------------------------------
class Plan:
    def __init__(self, name, sec, sysref_inclusive=False):
        self.name = name
        self.sysref_inclusive = sysref_inclusive   # bench: exactly 10 MHz allowed
        self.f_rf = F(sec.get("f_rf_mhz")) * MHZ if sec.get("f_rf_mhz") else None
        self.ref = F(sec.get("ref_mhz")) * MHZ if sec.get("ref_mhz") else self.f_rf
        self.adc = F(sec.get("adc_msps")) * MHZ
        self.dac = F(sec.get("dac_msps")) * MHZ
        self.fabric = [F(x.strip()) * MHZ for x in sec.get("fabric_mhz", "").split(",") if x.strip()]
        self.note = sec.get("note", "")
        self.lines = []          # report lines
        self.fail = []           # reasons it cannot run on the stock board
        self.warn = []
        self.pll1 = None         # (R1, N1, pfd)
        self.sysref = None       # (div, f)
        self.lmx = {}            # "ADC"/"DAC" -> dict

    # rule 1
    def folding(self):
        if not self.f_rf:
            return
        for tag, fs in (("ADC", self.adc), ("DAC", self.dac)):
            r = fs / self.f_rf
            h = r.numerator - 1
            self.lines.append("%s fs/f_RF = %s -> first harmonic on the carrier: %d" % (tag, r, h))
            if tag == "ADC" and h < 5:
                self.warn.append("ADC: harmonic %d folds onto the carrier (rule 1 wants a large numerator)" % h)

    # rule 2
    def limits(self):
        for tag, fs, (lo, hi) in (("ADC", self.adc, ADC_RANGE), ("DAC", self.dac, DAC_RANGE)):
            if not lo <= fs <= hi:
                self.fail.append("%s %s MS/s outside %s-%s MS/s" % (tag, mhz(fs), mhz(lo), mhz(hi)))

    # rule 4: LMK PLL1 locks the 160 MHz VCXO to the reference
    def pll1_plan(self):
        ref = self.ref
        if ref > CLKIN_MAX:
            self.fail.append("reference %s MHz above LMK CLKin max %s MHz" % (mhz(ref), mhz(CLKIN_MAX)))
            return
        g = fgcd(ref, VCXO)
        best = None
        k = 1
        while True:
            pfd = g / k
            r1, n1 = ref / pfd, VCXO / pfd
            if r1 > PLL1_RN_MAX or n1 > PLL1_RN_MAX:
                break
            if r1.denominator == 1 and n1.denominator == 1 and pfd <= 40 * MHZ:
                d = abs(pfd - PLL1_PFD_BENCH)
                if best is None or d < best[0]:
                    best = (d, int(r1), int(n1), pfd)
            k += 1
        if best is None:
            need = ref / g
            self.fail.append(
                "LMK PLL1 cannot lock the 160 MHz VCXO to %s MHz: the largest common "
                "phase-detector frequency is %s kHz, which needs R1 = %s (max %d)"
                % (mhz(ref), mhz(g * 1000), need, PLL1_RN_MAX))
            return
        _, r1, n1, pfd = best
        self.pll1 = (r1, n1, pfd)
        self.lines.append("LMK PLL1: CLKin1 %s MHz / R1 %d = VCXO 160 MHz / N1 %d = %s kHz"
                          % (mhz(ref), r1, n1, mhz(pfd * 1000)))

    # rule 3: one SYSREF from the LMK (VCO 3000 MHz / SYSREF_DIV)
    def sysref_plan(self):
        must = [self.adc, self.dac, LMX_REF] + self.fabric + ([self.f_rf] if self.f_rf else [])
        for d in range(SYSREF_DIV_MIN, SYSREF_DIV_MAX + 1):
            s = LMK_VCO / d
            if s > SYSREF_MAX or (s == SYSREF_MAX and not self.sysref_inclusive):
                continue
            if all(divides(s, f) for f in must):
                self.sysref = (d, s)
                break
        if self.sysref is None:
            g = must[0]
            for f in must[1:]:
                g = fgcd(g, f)
            self.fail.append("no SYSREF = 3000 MHz/D (D %d-%d, below 10 MHz) divides all clocks; "
                             "their common divisor is %s kHz"
                             % (SYSREF_DIV_MIN, SYSREF_DIV_MAX, mhz(g * 1000)))
            return
        d, s = self.sysref
        names = "ADC, DAC, LMX ref" + (", fabric" if self.fabric else "") + (", f_RF" if self.f_rf else "")
        self.lines.append("SYSREF: 3000 MHz / %d = %s MHz (divides %s)" % (d, mhz(s), names))
        if not self.fabric:
            self.warn.append("fabric clocks not given: SYSREF not checked against them (fabric_mhz = ...)")

    # LMX2594, integer-N from the 250 MHz LMK output
    def lmx_plan(self):
        for tag, fs, bench_r in (("ADC", self.adc, 10), ("DAC", self.dac, 10)):
            chdiv = next((c for c in LMX_CHDIV if LMX_VCO[0] <= fs * c <= LMX_VCO[1]), None)
            if chdiv is None:
                self.fail.append("%s %s MS/s: no LMX2594 channel divider puts the VCO in 7.5-15 GHz" % (tag, mhz(fs)))
                continue
            vco = fs * chdiv
            nmin = 28 if vco <= 12500 * MHZ else 32
            # the bench R (25 MHz phase detector) first, then the others from fast to slow
            for r in [bench_r] + [x for x in range(1, 256) if x != bench_r]:
                pfd = LMX_REF / r
                if pfd > LMX_PFD_MAX:
                    continue
                n = vco / pfd
                if n.denominator == 1 and n >= nmin:
                    self.lmx[tag] = dict(fs=fs, chdiv=chdiv, vco=vco, r=r, pfd=pfd, n=int(n))
                    self.lines.append("LMX %s: 250 MHz / R %d = %s MHz x N %d = VCO %s MHz / %d = %s MS/s"
                                      % (tag, r, mhz(pfd), int(n), mhz(vco), chdiv, mhz(fs)))
                    break
            else:
                self.fail.append("LMX %s: %s MS/s needs fractional-N from 250 MHz "
                                 "(not integer for any R; phase would not repeat after reset)"
                                 % (tag, mhz(fs)))

    # what the CLK104 rework (LMK distribution mode, RF straight to the LMX) would give
    def rework_note(self):
        if not self.f_rf:
            return
        parts = []
        for tag, fs in (("ADC", self.adc), ("DAC", self.dac)):
            chdiv = next((c for c in LMX_CHDIV if LMX_VCO[0] <= fs * c <= LMX_VCO[1]), None)
            if chdiv is None:
                return
            n = fs * chdiv / self.f_rf
            if n.denominator != 1:
                return
            parts.append("%s N %d" % (tag, n))
        for d in range(SYSREF_DIV_MIN, SYSREF_DIV_MAX + 1):
            s = self.f_rf / d
            if s < SYSREF_MAX and divides(s, self.adc) and divides(s, self.dac):
                parts.append("SYSREF f_RF/%d = %s MHz" % (d, mhz(s)))
                break
        self.lines.append("after the CLK104 rework (EXT_REF_DIST, RF as LMX reference): integer-N, "
                          + ", ".join(parts))

    def run(self):
        self.folding()
        self.limits()
        self.pll1_plan()
        self.sysref_plan()
        self.lmx_plan()
        if self.fail:
            self.rework_note()
        return not self.fail


# ---- register tables --------------------------------------------------------
def lmk_table(plan):
    regs = list(bench.LMK)

    def setreg(addr, val):
        for i, w in enumerate(regs):
            if (w >> 8) & 0x1FFF == addr:
                regs[i] = (addr << 8) | (val & 0xFF)
                return
        raise KeyError(hex(addr))

    r1, n1, _ = plan.pll1
    for hi, lo in ((0x153, 0x154), (0x155, 0x156)):        # CLKin0_R, CLKin1_R
        setreg(hi, (r1 >> 8) & 0x3F)
        setreg(lo, r1 & 0xFF)
    setreg(0x159, (n1 >> 8) & 0x3F)                         # PLL1_N
    setreg(0x15A, n1 & 0xFF)
    d, _ = plan.sysref
    setreg(0x13A, (d >> 8) & 0x1F)                          # SYSREF_DIV
    setreg(0x13B, d & 0xFF)
    return regs


def lmx_table(base, p):
    regs = list(base)

    def field(addr, shift, width, val):
        for i, w in enumerate(regs):
            if i < 2 or i == len(regs) - 1:
                continue                                    # reset words / final R0 handled below
            if w >> 16 == addr:
                m = ((1 << width) - 1) << shift
                regs[i] = (w & ~m & 0xFFFFFF) | ((val << shift) & m)
                return
        raise KeyError(addr)

    n, r, pfd, vco, chdiv = p["n"], p["r"], p["pfd"], p["vco"], p["chdiv"]
    field(0x24, 0, 16, n & 0xFFFF)                          # PLL_N[15:0]
    field(0x22, 0, 3, n >> 16)                              # PLL_N[18:16]
    field(0x0B, 4, 8, r)                                    # PLL_R
    field(0x4B, 6, 5, LMX_CHDIV.index(chdiv))               # CHDIV
    field(0x1F, 14, 1, 1 if chdiv > 2 else 0)               # CHDIV_DIV2
    field(0x25, 8, 6, 1 if vco <= 12500 * MHZ else 2)       # PFD_DLY_SEL (integer mode)
    f = pfd / MHZ
    hp = 0 if f <= 100 else 1 if f <= 150 else 2 if f <= 200 else 3
    lp = 0 if f >= 10 else 1 if f >= 5 else 2 if f >= F(5, 2) else 3
    r0 = regs[-1] & 0xFFFF
    r0 = (r0 & ~(0x3 << 7) & ~(0x3 << 5)) | (hp << 7) | (lp << 5)
    field(0x00, 0, 16, r0)
    regs[-1] = (0x00 << 16) | r0                            # final R0 write (FCAL)
    return regs


def tables(plan):
    return lmk_table(plan), lmx_table(bench.LMX_ADC, plan.lmx["ADC"]), lmx_table(bench.LMX_DAC, plan.lmx["DAC"])


def bench_plan():
    sec = {"ref_mhz": "10", "adc_msps": "2000", "dac_msps": "6400"}
    p = Plan("bench", sec, sysref_inclusive=True)   # the bench runs SYSREF at exactly 10 MHz
    p.run()
    return p


def selftest():
    p = bench_plan()
    if p.fail:
        print("SELFTEST: bench plan rejected: " + "; ".join(p.fail))
        return False
    lmk, adc, dac = tables(p)
    good = True
    for name, got, want in (("LMK", lmk, bench.LMK), ("LMX ADC", adc, bench.LMX_ADC), ("LMX DAC", dac, bench.LMX_DAC)):
        diff = [(i, hex(a), hex(b)) for i, (a, b) in enumerate(zip(got, want)) if a != b]
        if diff or len(got) != len(want):
            good = False
            print("SELFTEST %s differs from the bench table: %s" % (name, diff[:6]))
    if good:
        print("SELFTEST: bench plan (10 MHz ref, 2000/6400 MS/s, SYSREF 3000/%d) reproduces the "
              "bench LMK and both LMX tables bit for bit" % p.sysref[0])
    return good


def write_header(path, plans):
    out = ["/* Generated by tools/llrf-plan/llrf_plan.py from plans.ini - do not edit. */",
           "#ifndef LLRF_PLANS_H", "#define LLRF_PLANS_H", "", "#include <stdint.h>", "",
           "typedef struct {",
           "    const char *name;",
           "    double f_rf_mhz;          /* 0: bench plan, 10 MHz reference (INTERNAL) */",
           "    double ref_mhz;           /* reference on LMK CLKin these PLL1 dividers expect */",
           "    double adc_msps, dac_msps, sysref_mhz;",
           "    const uint32_t *lmk;      /* %d words, LMK04828 */" % len(bench.LMK),
           "    const uint32_t *lmx_adc;  /* %d words, LMX2594 for the ADC tiles */" % len(bench.LMX_ADC),
           "    const uint32_t *lmx_dac;  /* %d words, LMX2594 for the DAC tiles */" % len(bench.LMX_DAC),
           "} LlrfClockPlan;", ""]
    names = []
    for p in plans:
        lmk, adc, dac = tables(p)
        for suffix, t in (("lmk", lmk), ("lmx_adc", adc), ("lmx_dac", dac)):
            out.append("static const uint32_t llrf_%s_%s[%d] = {" % (p.name, suffix, len(t)))
            for i in range(0, len(t), 8):
                out.append("    " + ", ".join("0x%06X" % w for w in t[i:i + 8]) + ",")
            out.append("};")
        names.append(p)
        out.append("")
    out.append("static const LlrfClockPlan llrf_clock_plans[] = {")
    for p in names:
        out.append('    { "%s", %s, %s, %s, %s, %s, llrf_%s_lmk, llrf_%s_lmx_adc, llrf_%s_lmx_dac },'
                   % (p.name, mhz(p.f_rf) if p.f_rf else "0", mhz(p.ref), mhz(p.adc), mhz(p.dac),
                      mhz(p.sysref[1]), p.name, p.name, p.name))
    out += ["};", "#define LLRF_CLOCK_PLAN_COUNT (sizeof(llrf_clock_plans) / sizeof(llrf_clock_plans[0]))",
            "", "#endif", ""]
    with open(path, "w") as f:
        f.write("\n".join(out))


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser()
    ap.add_argument("plans", nargs="?", default=os.path.join(here, "plans.ini"))
    ap.add_argument("--header", help="write the verified plans as a C header")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args()

    if not selftest():
        return 2
    if a.selftest:
        return 0

    cp = configparser.ConfigParser()
    cp.read(a.plans)
    good, bad = [], []
    for name in cp.sections():
        p = Plan(name, cp[name])
        ok = p.run()
        print("\n== %s: f_RF %s MHz, ADC %s MS/s, DAC %s MS/s  ->  %s"
              % (name, mhz(p.f_rf) if p.f_rf else "-", mhz(p.adc), mhz(p.dac),
                 "OK (stock CLK104)" if ok else "NOT POSSIBLE on the stock CLK104"))
        if p.note:
            print("   " + p.note)
        for l in p.lines:
            print("   " + l)
        for w in p.warn:
            print("   warning: " + w)
        for f in p.fail:
            print("   FAIL: " + f)
        (good if ok else bad).append(p)
    if a.header:
        good = [bench_plan()] + good                # index 0: the bench plan (INTERNAL, self-tested)
        write_header(a.header, good)
        print("\nwrote %s (%d plans: %s)" % (a.header, len(good), ", ".join(p.name for p in good)))
    return 0 if not bad else 1


if __name__ == "__main__":
    sys.exit(main())
