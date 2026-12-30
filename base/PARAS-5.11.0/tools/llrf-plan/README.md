# LLRF clock-plan calculator (ZCU216 + CLK104)

Checks each RF frequency plan against the rules of the design doc
"Universal RFSoC LLRF — Clock Plan and Driver Design (ZCU216)" and writes the
CLK104 register tables for the plans that pass. The driver and the FSBL load
only plans from the generated `llrf_plans.h`.

```bash
cd tools/llrf-plan
python3 llrf_plan.py                          # self-test + report for plans.ini
python3 llrf_plan.py --header llrf_plans.h    # also write the C tables
python3 llrf_plan.py --selftest               # bench reproduction only
```

Exit code 0 = all plans possible, 1 = some are not (report says why),
2 = the self-test failed (do not use the output).

## What it assumes (the stock CLK104 as programmed on the bench)

Decoded from the working bench tables in `bench_clk104.py`:

| Part | Bench setting | Kept for every plan |
|---|---|---|
| LMK04828 PLL1 | 10 MHz on CLKin1 / 125 = 160 MHz VCXO / 2000 = 80 kHz | input divider changes to lock to the RF at about 80 kHz |
| LMK04828 PLL2 | 160 MHz / 4 × 3 × 25 = VCO 3000 MHz | yes |
| LMK outputs | /12 = 250 MHz (LMX references), /24 = 125 MHz | yes |
| SYSREF | 3000 MHz / 300 = 10 MHz, continuous | divider per plan, below 10 MHz |
| LMX2594 (ADC) | 250 / 10 = 25 MHz × 320 = 8000 MHz / 4 = 2000 MS/s | N, channel divider per plan |
| LMX2594 (DAC) | 25 MHz × 512 = 12800 MHz / 2 = 6400 MS/s | N, channel divider per plan |

Everything else in the tables (output formats, PLL2, lock detect, VCO
calibration start values) is copied from the bench. **Self-test:** the bench
plan (10 MHz reference, 2000/6400 MS/s) must give the bench tables bit for
bit, or nothing is written.

## Checks per plan

1. Harmonic folding: fs/f_RF = p/q, first harmonic on the carrier = p−1.
2. Converter limits: ADC 0.5–2.5 GS/s, DAC 0.5–9.85 GS/s.
3. One SYSREF = 3000 MHz / D (D 8–8191) below 10 MHz that divides f_RF,
   both sample rates, the 250 MHz LMX reference and the fabric clocks
   (`fabric_mhz =` in plans.ini; not checked when absent).
4. LMK PLL1 can lock the 160 MHz VCXO to the RF on CLKin1 (R and N up to
   16383, CLKin up to 750 MHz); the phase-detector frequency is kept close to
   the bench 80 kHz so the CLK104 PLL1 loop filter behaves as on the bench.
5. Both LMX2594 integer-N from 250 MHz (VCO 7.5–15 GHz, N ≥ 28/32), so the
   phase is the same after every reset.

Registers written per plan: LMK CLKin0_R/CLKin1_R (0x153–0x156),
PLL1_N (0x159–0x15A), SYSREF_DIV (0x13A–0x13B); LMX R34/R36 (N), R11 (R),
R75 (CHDIV), R31 (CHDIV_DIV2), R37 (PFD_DLY_SEL), R0 (FCAL_HPFD/LPFD_ADJ).

## Result for plans.ini (stock CLK104, RF as reference)

| Plan | ADC / DAC MS/s | LMK PLL1 R1 / N1 | SYSREF | LMX N (ADC / DAC) | Stock CLK104 |
|---|---|---|---|---|---|
| 150 MHz | 2250 / 6000 | 1875 / 2000 | 8.333 MHz | 360 / 480 | yes |
| 325 MHz | 2275 / 6500 | 4095 / 2016 | 8.333 MHz | 364 / 520 | yes |
| 650 MHz | 2275 / 6500 | 8125 / 2000 | 8.333 MHz | 364 / 520 | yes |
| 352.21 MHz | 2289.365 / 6339.78 | — | — | — | no: needs the rework |

352.21 MHz shares only a 10 kHz common frequency with the 160 MHz VCXO
(PLL1 would need R1 = 35221) and with the 3000 MHz LMK VCO, so no SYSREF
and no integer-N LMX setting exist. After the CLK104 rework
(`EXT_REF_DIST`, RF straight to the LMX references) it is integer-N:
ADC N 26, DAC N 36, SYSREF f_RF/36 = 9.784 MHz.
