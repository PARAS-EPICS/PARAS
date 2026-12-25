#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
llrf_cavity_sim.py -- pulsed RF cavity + LLRF feedback simulator.

Generates cavity-like waveforms (pickup, forward, reflected, reference) from
the baseband cavity envelope equation, with a digital PI feedback loop,
klystron saturation, detuning and beam loading. Output matches the PARAS
LLRF frame: 4 channels x 4096 int16 samples per pulse.

Model (complex envelopes, normalised so the nominal cavity field is 1.0):

    dV/dt = -w_half (1 - j x) V  +  w_half (2 beta / (1 + beta)) Vf  -  w_half Vb
    Vr    = V - Vf

    w_half = 2 pi f_half,  f_half = f0 / (2 QL),  x = df / f_half (detuning)
    Vb     = beam-induced voltage (steady state), b * exp(j phi_beam) when the
             beam is on

Steady state (tuned, no beam): V = 2 beta/(1+beta) Vf, reflection
Gamma = Vr/Vf = (beta-1)/(beta+1); detuned (beta = 1): |Gamma|^2 = x^2/(1+x^2).
The ODE is integrated exactly for an input held constant over each sample:

    V[n+1] = e^{aT} V[n] + (e^{aT} - 1)/a * u[n],   a = -w_half (1 - j x)

Feedback (in the "FPGA"), every sample, with a loop delay of d samples:

    e[n]  = Vsp - Vmeas[n - d]
    Vf[n] = Vff + Kp e[n] + Ki sum(e)          clipped to |Vf| <= Vf_max
    (anti-windup: the integrator holds while the drive is clipped)

Vff is the feed-forward drive for the setpoint at the nominal (tuned) state.

Signals at the ADCs (IF = fs/4, i.e. I/Q sampling):

    ch[n] = FS * gain * |S[n]| * cos(2 pi n/4 + arg S[n] + phase_offset) + noise

with S = V (pickup, after the cable phase), Vf (forward), Vr (reflected),
1 (reference). Powers: P_fwd = P_nom |Vf/Vf_nom|^2, P_refl = P_nom |Vr/Vf_nom|^2.

Usage:
    python3 llrf_cavity_sim.py                       # 1 pulse, plot to llrf_sim.png
    python3 llrf_cavity_sim.py --pulses 10 --out run.npz --plot run.png
    python3 llrf_cavity_sim.py --detune-hz 15000     # strongly detuned
    python3 llrf_cavity_sim.py --open-loop           # no feedback
    python3 llrf_cavity_sim.py --serve               # be the FPGA of the PARAS
                                                     # LLRFController IOC ("net" driver)
    python3 llrf_cavity_sim.py --help                # all parameters
Requires numpy; matplotlib only for --plot.
"""
import argparse
import math
import select
import socket
import struct
import sys
import time

import numpy as np

NSAMPLES = 4096          # PARAS LLRF frame length
FULL_SCALE = 30000.0     # ADC counts (int16, headroom kept)
CH_NAMES = ("pickup", "forward", "reflected", "reference")   # PARAS channel order


def build_parser():
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                formatter_class=argparse.ArgumentDefaultsHelpFormatter)
    g = p.add_argument_group("cavity")
    g.add_argument("--f0", type=float, default=352.21e6, help="RF frequency [Hz]")
    g.add_argument("--ql", type=float, default=8000.0, help="loaded Q")
    g.add_argument("--beta", type=float, default=1.0, help="coupling factor")
    g.add_argument("--detune-hz", type=float, default=2000.0, help="static detuning [Hz]")
    g.add_argument("--detune-walk-hz", type=float, default=200.0,
                   help="random wander of the detuning around --detune-hz "
                        "(1 sigma, mean-reverting, correlation ~50 pulses) [Hz]")
    g.add_argument("--cable-phase-deg", type=float, default=-37.0,
                   help="phase added by the pickup measurement chain [deg]")

    g = p.add_argument_group("RF drive")
    g.add_argument("--p-nom-kw", type=float, default=400.0, help="forward power for field 1.0, tuned")
    g.add_argument("--p-max-kw", type=float, default=600.0, help="klystron saturation")
    g.add_argument("--ampl-sp", type=float, default=1.0, help="field setpoint (1.0 = nominal)")
    g.add_argument("--phase-sp-deg", type=float, default=0.0, help="field phase setpoint [deg]")
    g.add_argument("--phase-rot-deg", type=float, default=37.0,
                   help="measurement phase rotation (compensates the cable) [deg]")

    g = p.add_argument_group("feedback")
    g.add_argument("--open-loop", action="store_true", help="feed-forward only, no feedback")
    g.add_argument("--kp", type=float, default=4.0, help="proportional gain")
    g.add_argument("--ki", type=float, default=0.05, help="integral gain per sample")
    g.add_argument("--loop-delay-us", type=float, default=1.0, help="feedback loop delay [us]")

    g = p.add_argument_group("timing")
    g.add_argument("--fs", type=float, default=4.0e6, help="ADC sample rate [Hz]")
    g.add_argument("--rf-on-us", type=float, default=50.0)
    g.add_argument("--rf-off-us", type=float, default=850.0)
    g.add_argument("--beam-on-us", type=float, default=300.0)
    g.add_argument("--beam-off-us", type=float, default=800.0)

    g = p.add_argument_group("beam")
    g.add_argument("--beam-load", type=float, default=0.2,
                   help="steady-state beam-induced voltage / nominal field (0 = no beam)")
    g.add_argument("--beam-phase-deg", type=float, default=-30.0,
                   help="beam phase relative to the field (synchronous phase) [deg]")

    g = p.add_argument_group("serve (act as the FPGA of the PARAS LLRFController IOC)")
    g.add_argument("--serve", action="store_true",
                   help="run continuously and serve frames to the IOC's 'net' LLRF driver")
    g.add_argument("--bind", default="0.0.0.0", help="address to listen on")
    g.add_argument("--port", type=int, default=29900, help="TCP port to listen on")
    g.add_argument("--rate", type=float, default=10.0, help="pulses (frames) per second")
    g.add_argument("--fpga-version", type=lambda v: int(v, 0), default=0x0201,
                   help="value of the FPGA_VERSION register")

    g = p.add_argument_group("output")
    g.add_argument("--pulses", type=int, default=1, help="number of pulses (frames)")
    g.add_argument("--seed", type=int, default=1, help="random seed")
    g.add_argument("--noise-counts", type=float, default=20.0, help="ADC noise, 1 sigma")
    g.add_argument("--out", help="save frames and envelopes to this .npz file")
    g.add_argument("--plot", default="llrf_sim.png", help="plot of the last pulse ('' = none)")
    return p


def wander(w, sigma, rng, rho=0.98):
    """Mean-reverting (Ornstein-Uhlenbeck) step: stationary 1 sigma = `sigma`."""
    return rho * w + sigma * math.sqrt(1.0 - rho * rho) * rng.normal()


class Cavity:
    """Pulsed cavity with LLRF feedback; simulate() returns one pulse."""

    def __init__(self, a):
        self.a = a
        self.T = 1.0 / a.fs
        self.f_half = a.f0 / (2.0 * a.ql)
        self.w_half = 2.0 * math.pi * self.f_half
        self.coupling = 2.0 * a.beta / (1.0 + a.beta)
        self.vf_nom = 1.0 / self.coupling                  # drive for field 1.0, tuned
        self.vf_max = self.vf_nom * math.sqrt(a.p_max_kw / a.p_nom_kw)
        self.delay = max(0, int(round(a.loop_delay_us * 1e-6 * a.fs)))
        self.detune_hz = a.detune_hz

    def window(self, t_us, on_us, off_us):
        return (t_us >= on_us) & (t_us < off_us)

    def simulate(self, detune_hz):
        a = self.a
        n = np.arange(NSAMPLES)
        t_us = n * self.T * 1e6
        rf = self.window(t_us, a.rf_on_us, a.rf_off_us)
        beam = self.window(t_us, a.beam_on_us, a.beam_off_us)

        x = detune_hz / self.f_half
        alpha = -self.w_half * (1.0 - 1j * x)              # cavity pole
        e_aT = np.exp(alpha * self.T)
        g_in = (e_aT - 1.0) / alpha                        # exact zero-order-hold input gain

        vsp = a.ampl_sp * np.exp(1j * math.radians(a.phase_sp_deg))
        vff = vsp * self.vf_nom                            # feed-forward drive
        vb = a.beam_load * np.exp(1j * math.radians(a.beam_phase_deg))
        rot = np.exp(1j * math.radians(a.cable_phase_deg + a.phase_rot_deg))   # measurement chain

        V = np.zeros(NSAMPLES, complex)
        Vf = np.zeros(NSAMPLES, complex)
        Vmeas = np.zeros(NSAMPLES, complex)
        integ = 0.0 + 0.0j
        v = 0.0 + 0.0j
        for k in range(NSAMPLES):
            Vmeas[k] = v * rot
            if rf[k]:
                drive = vff
                if not a.open_loop:
                    seen = Vmeas[k - self.delay] if k >= self.delay else 0.0
                    err = vsp - seen
                    integ += a.ki * err
                    drive = vff + a.kp * err + integ
                mag = abs(drive)
                if mag > self.vf_max:                      # klystron saturation
                    drive *= self.vf_max / mag
                    if not a.open_loop:
                        integ -= a.ki * err                # anti-windup: hold the integrator
            else:
                drive = 0.0
                integ = 0.0
            Vf[k] = drive
            V[k] = v
            u = self.w_half * (self.coupling * drive - (vb if beam[k] else 0.0))
            v = e_aT * v + g_in * u
        Vr = V - Vf
        return {"t_us": t_us, "V": V, "Vf": Vf, "Vr": Vr, "Vmeas": Vmeas,
                "rf": rf, "beam": beam, "detune_hz": detune_hz}

    def adc_frame(self, env, rng):
        """Four int16 channels at IF = fs/4 (PARAS order: pickup, forward, reflected, reference)."""
        a = self.a
        n = np.arange(NSAMPLES)
        carrier = np.exp(1j * 0.5 * math.pi * n)          # fs/4: 4 samples per IF cycle
        scale = FULL_SCALE / self.vf_max                   # forward at saturation = full scale
        sig = {
            "pickup": 0.9 * FULL_SCALE / max(1.2 * a.ampl_sp, 1e-9) * env["V"]
                      * np.exp(1j * math.radians(a.cable_phase_deg)),
            "forward": scale * env["Vf"],
            "reflected": scale * env["Vr"],
            "reference": 0.8 * FULL_SCALE * np.ones(NSAMPLES),
        }
        frame = np.zeros((4, NSAMPLES), np.int16)
        for c, name in enumerate(CH_NAMES):
            s = np.real(sig[name] * carrier) + rng.normal(0.0, a.noise_counts, NSAMPLES)
            frame[c] = np.clip(np.round(s), -32768, 32767).astype(np.int16)
        return frame

    def summary(self, env):
        """Flat-top scalars, like the PARAS LLRF readback registers."""
        a = self.a
        t = env["t_us"]
        flat = (t > a.beam_on_us + 50) & (t < a.beam_off_us - 10)
        if not flat.any():
            flat = env["rf"]
        vm = env["Vmeas"][flat]
        pf = a.p_nom_kw * np.abs(env["Vf"][flat] / self.vf_nom) ** 2
        pr = a.p_nom_kw * np.abs(env["Vr"][flat] / self.vf_nom) ** 2
        return {
            "AMPL_RB": float(np.mean(np.abs(vm))),
            "PHASE_RB_deg": float(np.degrees(np.angle(np.mean(vm)))),
            "AMPL_ERR_rms_pct": float(100 * np.std(np.abs(vm))),
            "FWD_POWER_kW": float(np.mean(pf)),
            "FWD_POWER_peak_kW": float(np.max(a.p_nom_kw * np.abs(env["Vf"] / self.vf_nom) ** 2)),
            "REFL_POWER_kW": float(np.mean(pr)),
            "REFL_POWER_peak_kW": float(np.max(a.p_nom_kw * np.abs(env["Vr"] / self.vf_nom) ** 2)),
            "DETUNE_Hz": float(env["detune_hz"]),
            "SATURATED": bool(np.any(np.isclose(np.abs(env["Vf"][flat]), self.vf_max))),   # flat-top
        }


def plot(cav, env, frame, path):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    a = cav.a
    t = env["t_us"]
    fig, ax = plt.subplots(4, 1, figsize=(10, 11), sharex=True)
    ax[0].plot(t, np.abs(env["Vmeas"]), label="cavity field |V| (pickup)")
    ax[0].axhline(a.ampl_sp, ls=":", c="gray", label="setpoint")
    ax[0].set_ylabel("field [norm.]")
    ax[1].plot(t, a.p_nom_kw * np.abs(env["Vf"] / cav.vf_nom) ** 2, label="forward")
    ax[1].plot(t, a.p_nom_kw * np.abs(env["Vr"] / cav.vf_nom) ** 2, label="reflected")
    ax[1].set_ylabel("power [kW]")
    ax[2].plot(t, np.degrees(np.angle(env["Vmeas"])) * (np.abs(env["Vmeas"]) > 0.05),
               label="field phase (measured)")
    ax[2].set_ylabel("phase [deg]")
    for c in (1, 2, 0):                                    # pickup drawn last, on top
        ax[3].plot(t, frame[c], lw=0.4, label=CH_NAMES[c] + " ADC (IF)")
    ax[3].set_ylabel("ADC counts")
    ax[3].set_xlabel("time [us]")
    for x in ax:
        for edge in (a.beam_on_us, a.beam_off_us):
            x.axvline(edge, c="r", lw=0.6, ls="--")
        x.legend(loc="upper right", fontsize=8)
        x.grid(alpha=0.3)
    mode = "open loop" if a.open_loop else "closed loop (Kp=%g, Ki=%g)" % (a.kp, a.ki)
    fig.suptitle("Cavity %.2f MHz, QL=%g (f1/2=%.1f kHz, tau=%.1f us), %s, detune %.0f Hz, "
                 "beam %.2f (red: beam on/off)"
                 % (a.f0 / 1e6, a.ql, cav.f_half / 1e3, 1e6 / cav.w_half, mode,
                    env["detune_hz"], a.beam_load), fontsize=9)
    fig.tight_layout()
    fig.savefig(path, dpi=110)


# ---- Serve mode: the "FPGA" of the PARAS LLRFController IOC ------------------
#
# Protocol: Demo/LLRFController/LLRFNetDriver.h. Register numbers are the
# llrf::Register enum in LLRFDriver.h, in this order (index 0 unused):
REGISTERS = ("", "CTRL_ENABLE", "RF_ON", "FAULT_RESET", "AMPL_SP", "PHASE_SP",
             "PHASE_ROTATION", "DETUNE_SP", "AMPL_RB", "PHASE_RB", "FWD_POWER",
             "REFL_POWER", "PICKUP_POWER", "DETUNE_RB", "LOCKED", "INTERLOCK",
             "FPGA_VERSION", "HEARTBEAT", "ACQ_SEQUENCE", "IRQ_COUNT", "BUFFER_OVERRUNS")
R = {name: i for i, name in enumerate(REGISTERS) if name}
TYPE_FRAME, TYPE_WRITE = 1, 2
HEADER = struct.Struct("<4sHHI")
INT32_MAX = 2**31 - 1


def clip32(v):
    return int(max(-INT32_MAX, min(INT32_MAX, round(v))))


class FpgaModel:
    """Registers, interlock and pulse generation for the serve mode."""

    def __init__(self, a):
        self.a = a
        self.cav = Cavity(a)
        self.rng = np.random.default_rng(a.seed)
        self.regs = [0] * len(REGISTERS)
        self.regs[R["AMPL_SP"]] = int(round(a.ampl_sp * 100000))       # milli-%
        self.regs[R["PHASE_SP"]] = int(round(a.phase_sp_deg * 1000))   # milli-deg
        self.regs[R["PHASE_ROTATION"]] = int(round(a.phase_rot_deg * 1000))
        self.regs[R["FPGA_VERSION"]] = a.fpga_version
        self.walk_hz = 0.0
        self.refl_high_pulses = 0
        self.sequence = 0

    def write(self, reg, value):
        name = REGISTERS[reg] if 0 < reg < len(REGISTERS) else "?"
        if name == "FAULT_RESET":
            if value:
                self.regs[R["INTERLOCK"]] = 0
                self.refl_high_pulses = 0
                print("FAULT_RESET: interlock cleared", flush=True)
            return
        if name in ("CTRL_ENABLE", "RF_ON", "AMPL_SP", "PHASE_SP", "PHASE_ROTATION", "DETUNE_SP"):
            self.regs[reg] = value
            print("write %s = %d" % (name, value), flush=True)
        else:
            print("ignored write to register %d (%s)" % (reg, name), flush=True)

    def pulse(self):
        """One pulse: returns (int16 frame [4][4096], registers)."""
        a, r = self.a, self.regs
        self.sequence += 1
        self.walk_hz = wander(self.walk_hz, a.detune_walk_hz, self.rng)
        residual = a.detune_hz + self.walk_hz - r[R["DETUNE_SP"]]
        drive = r[R["RF_ON"]] != 0 and r[R["INTERLOCK"]] == 0

        a.ampl_sp = r[R["AMPL_SP"]] / 100000.0
        a.phase_sp_deg = r[R["PHASE_SP"]] / 1000.0
        a.phase_rot_deg = r[R["PHASE_ROTATION"]] / 1000.0
        a.open_loop = r[R["CTRL_ENABLE"]] == 0

        if drive:
            env = self.cav.simulate(residual)
            s = self.cav.summary(env)
        else:
            z = np.zeros(NSAMPLES, complex)
            env = {"V": z, "Vf": z, "Vr": z, "Vmeas": z, "t_us": None}
            s = {"AMPL_RB": 0.0, "PHASE_RB_deg": 0.0, "FWD_POWER_kW": 0.0,
                 "REFL_POWER_kW": 0.0, "SATURATED": False}
        frame = self.cav.adc_frame(env, self.rng)

        # Interlock: flat-top reflected above half the forward power for 3 pulses.
        if s["FWD_POWER_kW"] > 1.0 and s["REFL_POWER_kW"] > 0.5 * s["FWD_POWER_kW"]:
            self.refl_high_pulses += 1
        else:
            self.refl_high_pulses = 0
        if self.refl_high_pulses >= 3 and not r[R["INTERLOCK"]]:
            r[R["INTERLOCK"]] = 1
            print("INTERLOCK tripped: reflected %.0f kW > half of forward %.0f kW"
                  % (s["REFL_POWER_kW"], s["FWD_POWER_kW"]), flush=True)

        ampl_pct = 100.0 * s["AMPL_RB"]
        phase_err = (s["PHASE_RB_deg"] - a.phase_sp_deg + 180.0) % 360.0 - 180.0
        r[R["AMPL_RB"]] = clip32(ampl_pct * 1000)
        r[R["PHASE_RB"]] = clip32(s["PHASE_RB_deg"] * 1000)
        r[R["FWD_POWER"]] = clip32(s["FWD_POWER_kW"] * 1e6)       # milliwatt
        r[R["REFL_POWER"]] = clip32(s["REFL_POWER_kW"] * 1e6)
        r[R["PICKUP_POWER"]] = clip32(1000.0 * s["AMPL_RB"] ** 2)  # 1 W at nominal field
        r[R["DETUNE_RB"]] = clip32(residual)
        r[R["LOCKED"]] = int(drive and not a.open_loop and not s["SATURATED"]
                             and abs(ampl_pct - 100.0 * a.ampl_sp) < 0.5 and abs(phase_err) < 0.5)
        r[R["HEARTBEAT"]] += 1
        r[R["IRQ_COUNT"]] += 1
        r[R["ACQ_SEQUENCE"]] = self.sequence & 0x7FFFFFFF
        return frame, list(r)

    def message(self, frame, regs):
        payload = (struct.pack("<Q", self.sequence) +
                   struct.pack("<%di" % len(REGISTERS), *regs) +
                   np.ascontiguousarray(frame, dtype="<i2").tobytes())
        return HEADER.pack(b"LLRF", TYPE_FRAME, 0, len(payload)) + payload


def read_writes(conn, buf, model):
    """Apply every complete WRITE message waiting on the socket. False if closed."""
    while True:
        ready, _, _ = select.select([conn], [], [], 0)
        if not ready:
            break
        data = conn.recv(4096)
        if not data:
            return False
        buf.extend(data)
    while len(buf) >= HEADER.size:
        magic, mtype, _, length = HEADER.unpack_from(buf)
        if magic != b"LLRF":
            raise ValueError("bad header from the IOC")
        if len(buf) < HEADER.size + length:
            break
        body = bytes(buf[HEADER.size:HEADER.size + length])
        del buf[:HEADER.size + length]
        if mtype == TYPE_WRITE and length == 8:
            reg, value = struct.unpack("<Ii", body)
            model.write(reg, value)
    return True


def serve(a):
    model = FpgaModel(a)
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((a.bind, a.port))
    srv.listen(1)
    print("LLRF model: %.2f MHz, QL %g (f1/2 %.1f kHz), %g pulses/s, listening on %s:%d"
          % (a.f0 / 1e6, a.ql, model.cav.f_half / 1e3, a.rate, a.bind, a.port), flush=True)
    period = 1.0 / a.rate
    while True:
        conn, peer = srv.accept()
        conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        print("IOC connected from %s:%d" % peer, flush=True)
        buf = bytearray()
        next_t = time.monotonic()
        last_report = next_t
        try:
            while True:
                if not read_writes(conn, buf, model):
                    break
                frame, regs = model.pulse()
                conn.sendall(model.message(frame, regs))
                now = time.monotonic()
                if now - last_report >= 5.0:
                    last_report = now
                    print("seq %d  RF %s  %s  ampl %.2f %%  fwd %.0f kW  refl %.1f kW  detune %d Hz%s%s"
                          % (model.sequence, "on" if regs[R["RF_ON"]] else "off",
                             "closed" if regs[R["CTRL_ENABLE"]] else "open",
                             regs[R["AMPL_RB"]] / 1000.0, regs[R["FWD_POWER"]] / 1e6,
                             regs[R["REFL_POWER"]] / 1e6, regs[R["DETUNE_RB"]],
                             "  LOCKED" if regs[R["LOCKED"]] else "",
                             "  INTERLOCK" if regs[R["INTERLOCK"]] else ""), flush=True)
                next_t += period
                delay = next_t - time.monotonic()
                if delay > 0:
                    time.sleep(delay)
                else:
                    next_t = time.monotonic()      # running late: do not try to catch up
        except (OSError, ValueError) as e:
            print("connection ended: %s" % e, flush=True)
        finally:
            conn.close()
        print("IOC disconnected; waiting for it to reconnect", flush=True)



def main(argv=None):
    a = build_parser().parse_args(argv)
    if a.serve:
        try:
            serve(a)
        except KeyboardInterrupt:
            pass
        return 0
    rng = np.random.default_rng(a.seed)
    cav = Cavity(a)
    frames, envs = [], []
    detune = a.detune_hz
    walk = 0.0
    for p in range(a.pulses):
        env = cav.simulate(detune)
        frame = cav.adc_frame(env, rng)
        frames.append(frame)
        envs.append(env)
        s = cav.summary(env)
        print("pulse %3d  " % (p + 1) + "  ".join(
            "%s=%s" % (k, ("%.4g" % v) if isinstance(v, float) else v) for k, v in s.items()))
        walk = wander(walk, a.detune_walk_hz, rng)
        detune = a.detune_hz + walk
    if a.out:
        np.savez_compressed(
            a.out, frames=np.array(frames), channels=np.array(CH_NAMES),
            t_us=envs[-1]["t_us"],
            V=np.array([e["V"] for e in envs]), Vf=np.array([e["Vf"] for e in envs]),
            Vr=np.array([e["Vr"] for e in envs]),
            detune_hz=np.array([e["detune_hz"] for e in envs]))
        print("saved", a.out)
    if a.plot:
        plot(cav, envs[-1], frames[-1], a.plot)
        print("plot", a.plot)
    return 0


if __name__ == "__main__":
    sys.exit(main())
