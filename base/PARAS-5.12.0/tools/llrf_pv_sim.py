#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
llrf_pv_sim.py -- the Python cavity model as a PVA client of a PARAS IOC.

Every pulse it
  1. reads the setpoints from the IOC:   CTRL:ENABLE, CTRL:RF_ON, CTRL:RESET,
                                         SP:AMPL, SP:PHASE, SP:PHASE_ROT,
                                         SP:DETUNE, DIAG:WAVE_DIVIDER
  2. runs the cavity equations for one pulse (llrf_cavity_sim.py: baseband
     envelope equation, PI feedback with anti-windup, klystron saturation,
     detuning, beam loading, latched interlock)
  3. writes the results to the IOC:      RB:*, STAT:*, DIAG:FRAMES,
                                         DIAG:WAVE_DIVIDER_RB, and every
                                         WAVE_DIVIDER pulses WF:PICKUP/FWD/REFL/REF

No LLRF device support or driver is involved: the IOC runs
Demo/LLRFController/db/llrf_controller_soft.db (Soft Channel records with the
same PV names as llrf_controller.db), so the GUI and pvxget work unchanged.
Alarms (ai HIGH/HIHI, bo ZSV/OSV) and time stamps are applied by the IOC.

    ./build/FREERTOS/PVAServerDemo Demo/LLRFController/db/llrf_controller_soft.db build/FREERTOS/parasSupport.dbd
    python3 tools/llrf_pv_sim.py                          # IOC on this machine
    python3 tools/llrf_pv_sim.py --rate 2 --ql 6000       # any llrf_cavity_sim.py option

The IOC is found over TCP (EPICS_PVA_NAME_SERVERS, default 127.0.0.1:5075),
which also works with the IOC in the FreeRTOS POSIX simulator on this host.
Requires numpy and p4p (python -m pip install p4p).
"""
import os
import sys
import time

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import llrf_cavity_sim as model_lib          # noqa: E402  (same folder)

R = model_lib.R

SETPOINTS = [                                # PV suffix, register, scale to register units
    ("CTRL:ENABLE", "CTRL_ENABLE", 1),
    ("CTRL:RF_ON", "RF_ON", 1),
    ("SP:AMPL", "AMPL_SP", 1000),            # %   -> milli-%
    ("SP:PHASE", "PHASE_SP", 1000),          # deg -> milli-deg
    ("SP:PHASE_ROT", "PHASE_ROTATION", 1000),
    ("SP:DETUNE", "DETUNE_SP", 1),           # Hz
]
WAVES = [("WF:PICKUP", 0), ("WF:FWD", 1), ("WF:REFL", 2), ("WF:REF", 3)]


class P4PClient:
    """get/put lists of PVs in parallel with p4p."""

    def __init__(self, name_servers, addr_list):
        try:
            from p4p.client.thread import Context
        except ImportError:
            sys.exit("p4p is needed: python -m pip install p4p")
        conf = {"EPICS_PVA_NAME_SERVERS": name_servers,
                "EPICS_PVA_ADDR_LIST": addr_list,
                "EPICS_PVA_AUTO_ADDR_LIST": "NO"}
        self.ctx = Context("pva", conf=conf, useenv=False)

    def get(self, names, timeout=2.0):
        out = self.ctx.get(names, timeout=timeout, throw=False)
        return [v if isinstance(v, Exception) else self._number(v) for v in out]

    @staticmethod
    def _number(v):
        # NTEnum (bo) unwraps to an int-like ntenum; NTScalar to a float/int subclass.
        try:
            return float(v)
        except (TypeError, ValueError):
            return v

    def put(self, names, values, timeout=2.0):
        return self.ctx.put(names, values, timeout=timeout, throw=False)

    def close(self):
        self.ctx.close()


def build_parser():
    p = model_lib.build_parser()
    p.description = __doc__.split("\n\n")[0]
    g = p.add_argument_group("PVA client")
    g.add_argument("--prefix", default="LLRF:CAV01:", help="PV prefix")
    g.add_argument("--name-servers", default=os.environ.get("EPICS_PVA_NAME_SERVERS", "127.0.0.1:5075"),
                   help="IOC address(es) for TCP search")
    g.add_argument("--addr-list", default=os.environ.get("EPICS_PVA_ADDR_LIST", ""),
                   help="UDP search addresses (optional)")
    p.set_defaults(rate=5.0, plot="")
    return p


class PvSimulator:
    def __init__(self, a, client):
        self.a = a
        self.client = client
        self.model = model_lib.FpgaModel(a)
        self.pv = lambda s: a.prefix + s
        self.read_names = [self.pv(s) for s, _, _ in SETPOINTS] + \
                          [self.pv("CTRL:RESET"), self.pv("DIAG:WAVE_DIVIDER")]
        self.last_sp = None
        self.pulses = 0
        self.late = 0
        self.put_errors = 0

    def read_setpoints(self):
        """Copy the IOC's setpoints into the model. False if the IOC is not reachable."""
        vals = self.client.get(self.read_names)
        bad = [n for n, v in zip(self.read_names, vals) if isinstance(v, Exception)]
        if bad:
            raise ConnectionError("cannot read %s (%s)" % (bad[0], vals[self.read_names.index(bad[0])]))
        regs = self.model.regs
        for (suffix, reg, scale), v in zip(SETPOINTS, vals):
            regs[R[reg]] = int(round(float(v) * scale))
        sp = tuple(vals[:len(SETPOINTS)])
        if sp != self.last_sp:
            print("setpoints: " + "  ".join("%s=%g" % (s, float(v)) for (s, _, _), v in zip(SETPOINTS, sp)),
                  flush=True)
            self.last_sp = sp
        reset, divider = vals[-2], vals[-1]
        if float(reset) != 0:
            self.model.write(R["FAULT_RESET"], 1)
            self.client.put([self.pv("CTRL:RESET")], [0])        # a pulse: back to Idle
        return max(1, int(round(float(divider))))

    def publish(self, frame, regs, divider):
        names, values = [], []

        def add(suffix, value):
            names.append(self.pv(suffix))
            values.append(value)

        add("RB:AMPL", regs[R["AMPL_RB"]] / 1000.0)              # %
        add("RB:PHASE", regs[R["PHASE_RB"]] / 1000.0)            # deg
        add("RB:FWD_PWR", regs[R["FWD_POWER"]] / 1e6)           # kW
        add("RB:REFL_PWR", regs[R["REFL_POWER"]] / 1e6)         # kW
        add("RB:PICKUP_PWR", regs[R["PICKUP_POWER"]] / 1000.0)  # W
        add("RB:DETUNE", float(regs[R["DETUNE_RB"]]))           # Hz
        add("STAT:LOCKED", int(regs[R["LOCKED"]]))
        add("STAT:INTERLOCK", int(regs[R["INTERLOCK"]]))
        add("STAT:HEARTBEAT", int(regs[R["HEARTBEAT"]]))
        add("STAT:SEQUENCE", int(regs[R["ACQ_SEQUENCE"]]))
        add("STAT:IRQ_COUNT", int(regs[R["IRQ_COUNT"]]))
        add("STAT:OVERRUNS", self.late)
        add("STAT:FPGA_VERSION", int(regs[R["FPGA_VERSION"]]))
        add("DIAG:FRAMES", self.pulses)
        add("DIAG:WAVE_DIVIDER_RB", divider)
        if self.pulses % divider == 0:
            for suffix, ch in WAVES:
                add(suffix, frame[ch].astype(np.float64))
        results = self.client.put(names, values)
        failed = [(n, r) for n, r in zip(names, results) if isinstance(r, Exception)]
        if failed:
            self.put_errors += len(failed)
            if self.put_errors == len(failed):                 # report the first time only
                print("put failed: %s: %s" % failed[0], flush=True)

    def run(self):
        a = self.a
        print("LLRF PV simulator: %.2f MHz, QL %g (f1/2 %.1f kHz), %g pulses/s, IOC %s, prefix %s"
              % (a.f0 / 1e6, a.ql, self.model.cav.f_half / 1e3, a.rate, a.name_servers, a.prefix),
              flush=True)
        period = 1.0 / a.rate
        next_t = time.monotonic()
        last_report = next_t
        waiting = False
        while True:
            try:
                divider = self.read_setpoints()
            except ConnectionError as e:
                if not waiting:
                    print("waiting for the IOC: %s" % e, flush=True)
                    waiting = True
                time.sleep(1.0)
                next_t = time.monotonic()
                continue
            if waiting:
                print("IOC reachable", flush=True)
                waiting = False
            frame, regs = self.model.pulse()
            self.pulses += 1
            self.publish(frame, regs, divider)

            now = time.monotonic()
            if now - last_report >= 5.0:
                last_report = now
                print("pulse %d  RF %s  %s  ampl %.2f %%  fwd %.0f kW  refl %.1f kW  detune %d Hz%s%s%s"
                      % (self.pulses, "on" if regs[R["RF_ON"]] else "off",
                         "closed" if regs[R["CTRL_ENABLE"]] else "open",
                         regs[R["AMPL_RB"]] / 1000.0, regs[R["FWD_POWER"]] / 1e6,
                         regs[R["REFL_POWER"]] / 1e6, regs[R["DETUNE_RB"]],
                         "  LOCKED" if regs[R["LOCKED"]] else "",
                         "  INTERLOCK" if regs[R["INTERLOCK"]] else "",
                         "  (late %d)" % self.late if self.late else ""), flush=True)
            next_t += period
            delay = next_t - time.monotonic()
            if delay > 0:
                time.sleep(delay)
            else:
                self.late += 1                                  # the IOC round trips take longer than a period
                next_t = time.monotonic()


def main(argv=None, client=None):
    a = build_parser().parse_args(argv)
    client = client or P4PClient(a.name_servers, a.addr_list)
    try:
        PvSimulator(a, client).run()
    except KeyboardInterrupt:
        pass
    finally:
        client.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
