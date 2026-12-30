<p align="center"><img src="../../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# LLRF controller IOC driven by a Python cavity model

The tutorial IOC (`README.md`) normally uses the built-in C++ simulator
(`@sim`), which produces steady-state IF tones. This variant replaces it with
`tools/llrf_cavity_sim.py`, a pulsed-cavity model whose waveforms show fill,
flat-top with beam loading, decay and the reflected-power spikes at both pulse
edges. The Python program plays the FPGA; every `LLRF:CAV01:*` PV follows it.

```
 pvxget / pvxput / QE GUI
        |  PVA
 PARAS IOC: records -> DevLLRF -> llrf::NetDriver ("@net")
        |  TCP 29900 (IOC connects out)
 tools/llrf_cavity_sim.py --serve      (the "FPGA": cavity + feedback)
```

`DevLLRF`, I/O Intr scanning, priorities and time stamps are unchanged; only
the driver differs.

## 1. Run on Linux

```
make OS=LINUX
python3 tools/llrf_cavity_sim.py --serve                      # terminal 1
./build/LINUX/PVAServerDemo Demo/LLRFController/db/llrf_controller_net.db build/LINUX/parasSupport.dbd   # terminal 2
```

## 2. Run on the FreeRTOS POSIX simulator

The IOC connects *out* through libslirp, so no extra port forward is needed;
the slirp gateway address reaches the host's loopback.

```
make OS=FREERTOS
python3 tools/llrf_cavity_sim.py --serve
PARAS_LLRF_NET=172.19.192.1:29900 ./build/FREERTOS/PVAServerDemo \
    Demo/LLRFController/db/llrf_controller_net.db build/FREERTOS/parasSupport.dbd
```

Use your slirp gateway address (the `configGATEWAY_ADDR*` of the simulator's
`FreeRTOSConfig.h`). `configMAX_PRIORITIES` must be at least 16
(`docs/PRIORITIES.md`). Client side, as for any PARAS IOC on the simulator:
`export EPICS_PVA_NAME_SERVERS=127.0.0.1:5075` (or the broadcast address).

## 3. Operate

```
pvxput LLRF:CAV01:CTRL:RF_ON 1          # open loop: field 83 %, phase +11 deg (beam loading)
pvxput LLRF:CAV01:CTRL:ENABLE 1         # closed loop: 100 %, ~556 kW, LOCKED
pvxput LLRF:CAV01:SP:AMPL 80            # 80 %, ~382 kW
pvxmonitor LLRF:CAV01:RB:AMPL LLRF:CAV01:RB:FWD_PWR LLRF:CAV01:STAT:LOCKED
pvxmonitor LLRF:CAV01:WF:REFL           # reflected: spikes at RF on and off
pvxget LLRF:CAV01:ND:PICKUP             # NTNDArray, int16
```

Interlock: `pvxput LLRF:CAV01:SP:DETUNE -25000` puts the cavity ~23 kHz off
resonance; reflected power exceeds half the forward power for 3 pulses,
`STAT:INTERLOCK` goes `Tripped` (MAJOR) and RF goes off. Restore with
`pvxput LLRF:CAV01:SP:DETUNE 0`, then `pvxput LLRF:CAV01:CTRL:RESET 1`.

## 4. What the model computes

Complex envelopes, field normalised to 1.0 at nominal:

```
dV/dt = -w_half (1 - j x) V + w_half (2 beta/(1+beta)) Vf - w_half Vb      x = df / f_half
Vr    = V - Vf
Vf    = Vff + Kp e + Ki sum(e),  e = Vsp - Vmeas (1 us delayed), |Vf| <= Vf_max (anti-windup)
```

Per pulse it sends 4 x 4096 int16 samples (pickup, forward, reflected,
reference) at IF = fs/4, and the readback registers from the flat-top:

| Register | PV | From the model |
|---|---|---|
| AMPL_RB, PHASE_RB | RB:AMPL (%), RB:PHASE (deg) | mean measured field on the flat-top |
| FWD_POWER, REFL_POWER | RB:FWD_PWR, RB:REFL_PWR (kW) | mean power on the flat-top |
| PICKUP_POWER | RB:PICKUP_PWR (W) | 1 W at nominal field |
| DETUNE_RB | RB:DETUNE (Hz) | static + wander - tuner (SP:DETUNE) |
| LOCKED | STAT:LOCKED | closed loop, not saturated, within 0.5 % / 0.5 deg |
| INTERLOCK | STAT:INTERLOCK | latched: reflected > half forward for 3 pulses |
| HEARTBEAT, ACQ_SEQUENCE, IRQ_COUNT, FPGA_VERSION | STAT:* | counters, 0x0201 |

Defaults (all options, `--help`): 352.21 MHz, QL 8000 (f1/2 22 kHz, tau
7.2 us), beta 1, 400 kW nominal, 600 kW klystron, RF 50-850 us, beam 300-800 us
(load 0.2 at -30 deg), detuning 2 kHz +/- 200 Hz, 10 pulses/s, fs 4 MS/s.
Change them to your cavity's values, e.g.
`--f0 352.21e6 --ql 6000 --rate 25 --beam-load 0.3`.

## 5. The IOC side

- `@net` takes the model's address from `PARAS_LLRF_NET` (`host:port`), else
  `127.0.0.1:29900`; `@net:<IPv4>:<port>` fixes it in the database.
- The IOC owns the setpoints: they are cached in the driver (outputs start
  bumpless, even with no model), sent after each frame, and all re-sent on every
  (re)connect, so a restarted model resumes where it was.
- Without the model the driver retries every second. Records keep their last
  values; `STAT:HEARTBEAT` stops counting.
- `llrf_controller_net.db` differs from `llrf_controller.db` only in device
  name, power units (kW), tuner range (+/-50 kHz), detuning alarms
  (+/-5/10 kHz), `WAVE_DIVIDER` 1 and `FPGA_VERSION` updated from frames.

## Protocol (`LLRFNetDriver.h`)

Little-endian, TCP, model is the server:

| Message | Direction | Payload |
|---|---|---|
| header | both | `"LLRF"`, uint16 type, uint16 0, uint32 payload length |
| 1 FRAME | model -> IOC | uint64 sequence, int32 registers[21] (index 0 unused), int16 samples[4][4096] |
| 2 WRITE | IOC -> model | uint32 register, int32 value |

Register numbers are `llrf::Register` (LLRFDriver.h). A real FPGA bridge, or
the same model in C++, can speak this protocol unchanged.
