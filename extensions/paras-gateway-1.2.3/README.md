<p align="center"><img src="docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# The PARAS gateway

The PARAS gateway is the one door between the control room and the LLRF
boards. Clients see **aliases**, the PV names of the TIFRLinac station
(`M1R1:LLRF:AMPER`, …). They reach them over Secure PVA (docs/SPVA.md), and
plain PVA or CA where that is wanted. Each alias mirrors one PV of a board on
the private machine network. Clients never reach a board directly.

```
control room (TIFRLinac, PVXS tools)      gateway host (Linux)                  machine network
  SPVA, x509 certificate   ──TLS 1.3──▶   gateway IOC (GatewayApp)        ──PVA──▶  BZ10V2 / ZCU216 boards
                                          one "Gateway" record per alias          PARAS on FreeRTOS,
                                          (673 for the TIFR LINAC)                CAV1..CAV4 each
```

Control loops and machine protection run in the FPGAs. The gateway carries only
the supervisory channel: setpoints, modes, readbacks and waveforms.

## 1. Build and run

This project is a TOP of PARAS applications (PARAS core: docs/APPS.md). It
builds against the core named in `configure/RELEASE`.

```sh
# make builds PARAS base (configure/RELEASE) first, as configure/CONFIG_SITE says:
# PARAS_BASE_CONFIG=config/ca_pva.config PARAS_BASE_OPTIONS=PARAS_PROTO_SPVA=y
# (PVA + SPVA + CA + client); PARAS_BASE_BUILD=NO to use base as it is.
make                                   # bin/LINUX/gateway, db/tifr_gateway.db (shared core libraries)
make test                              # tests/gateway_test.py
make dist                              # dist/paras-gateway-<version>-LINUX.tar.gz (static, for the gateway host)

cd iocBoot/iocGateway
BOARD_ADDR_LIST="10.0.0.255" ../../bin/LINUX/gateway st.cmd
```

| File | Role |
|------|------|
| `GatewayApp/src/DevGateway.*` | the "Gateway" device support |
| `GatewayApp/src/gatewayModule.cpp` | registers it as a PARAS support module (`devAiGateway`, …, DTYP "Gateway") |
| `GatewayApp/src/gatewayMain.cpp` | the IOC: `paras::iocMain` plus the module |
| `GatewayApp/Makefile` | generates `Db/tifr_gateway.db` from `TIFRLINAC_INI` (default: paras-apps' `Apps/TIFRLinac/tifrlinac.ini`, `PARAS_APPS` in `configure/CONFIG_SITE`) and `tools/tifr_gateway.conf` |
| `iocBoot/iocGateway/st.cmd` | start-up: TLS keychain, board addresses, aliases, `iocInit` |

The gateway's PARAS client takes `EPICS_PVA_*` and `EPICS_CA_*` for the board
side. Its servers take `EPICS_PVAS_*` and the TLS settings (core
`docs/SPVA.md`) for the control-room side. On a host with two network
interfaces, give each side its own addresses.

The shell command `dbior` lists the gateway records whose board PV is not
connected, or whose puts failed.

## 2. The "Gateway" device support

```
record(ai, "M1R1:LLRF:AMPER") {
    field(DTYP, "Gateway")
    field(INP,  "@pva://BZ10-01:CAV1:AMPER")
    field(SCAN, "I/O Intr")
}
record(ao, "M1R1:LLRF:LPHS_SET") {
    field(DTYP, "Gateway")
    field(OUT,  "@pva://BZ10-01:CAV1:LPHS_SET timeout=5")
    field(SCAN, "I/O Intr")
}
```

Records: `ai`, `ao`, `bi`, `bo`, `longin`, `longout`, `mbbi`, `mbbo`, and
`waveform` (FTVL `DOUBLE`).

**Link format:** the upstream name (`pva://NAME`, `ca://NAME`, or a bare name
for the client's default protocol), then `timeout=SECONDS` (default 5), the
longest time a put may take on the board. A wrong link stops the IOC at
initialization, naming the record.

| What | Behaviour |
|------|-----------|
| Reads | One monitor per record on its board PV, shared by every client of the alias (fan-out). Each board update processes the record: value, alarm and the board's time stamp are copied. |
| Metadata | Units, precision, display and drive limits, and state strings (`LOCKED`/`UNLOCKED`, `OFF`/`ON`, `PULSE`/`CW`) come from the board PV, so the database does not repeat them. |
| Outputs | Follow the board value like inputs. A change made on the board, such as a loop switched off by an interlock, shows at once. |
| Puts | A put to an output alias is written to the board. It completes only when the board has processed it, and the board's drive limits hold. If the board is unreachable, refuses the put or does not answer within `timeout`, the put fails and the alias keeps its value. Every failure is logged. |
| Alarms | The board's alarm passes through (for example MAJOR/HIHI) and clears with it. INVALID/COMM shows while the board PV is disconnected, and INVALID/UDF until the first update. When the board comes back, everything recovers by itself. |

## 3. TIFR LINAC aliases: `tools/gateway`

`tools/make_gateway_db.py` builds the gateway database from the station's own
`tifrlinac.ini`, so the screen and the gateway always agree on PV names. It
uses one configuration file, `tifr_gateway.conf`:

| Section | Content |
|---------|---------|
| `[upstream]` | `protocol` (pva or ca), put `timeout`, `boardPattern` = `{board}:{cav}:{suffix}` |
| `[modules]` | `M1 = BZ10-01` … The resonators MnR1..MnR4 are cavities CAV1..CAV4 of that board. |
| `[resonators]` | Resonators outside the modules: `SB = <board>:<cavity>`. |
| `[waveforms]` | Per-cavity waveforms beyond the station rows: `WF:PICKUP = 4096` … Start: the four of the LLRF demo. |
| `[skip]` | Station columns that are not resonators (`PHS`). |
| `[aliases]` | Any other alias: `PHS:LLRF:REF1_SET = ao BZ10-08:PHS:REF1_SET`. These are the PHS column: reference 1, reference 2 and the loop phase shifter. |

Record types follow the station rows:

| Station rows | Record type |
|--------------|-------------|
| Value rows | `ai` |
| LOCK, CARD | `bi` |
| Output rows (PHFB, AMFB, AMPLR, LOOP, LOOPMODE) | `bo` |
| Slider set PV (LPHS_SET), pulse times | `ao` |
| Slider readback (LPHS) | `ai` |
| Waveforms | `waveform` |

The default configuration gives **673 aliases**: 29 resonators × (19 station
PVs + 4 waveforms) + 6 PHS. It uses 8 boards, with 92 board PVs per four-cavity
board.

```sh
make_gateway_db.py tifrlinac.ini tifr_gateway.conf --list        # alias -> board PV
make_gateway_db.py tifrlinac.ini tifr_gateway.conf --sim DIR     # + one soft-record IOC database per board
```

The generator refuses to write a database if a resonator has no board, an
alias is defined twice, or a board PV is used by two aliases.

**Still to confirm:**

- the board and PV names of the PHS phase shifters
- the board and cavity of `SB`
- the real waveform list (names, elements)

These placeholders are marked in `tifr_gateway.conf`.

**Every board runs the same firmware** with generic names (`CAV1`…`CAV4`).
Only its prefix (`BZ10-01`) differs, and it comes from the board's identity
file. A board swap is one line in `[modules]`.

### Try it without hardware

```sh
python3 tools/gateway/make_gateway_db.py tifrlinac.ini tifr_gateway.conf --sim /tmp/boards > /tmp/gw.db
# one IOC per board (the gateway program is a plain IOC too), each on its own ports:
EPICS_PVA_SERVER_PORT=15085 EPICS_PVA_BROADCAST_PORT=15086 EPICS_CA_SERVER_PORT=15074 \
    bin/LINUX/gateway --no-shell /tmp/boards/BZ10-01.db &
...
EPICS_PVA_ADDR_LIST="127.0.0.1:15086 ..." EPICS_PVA_AUTO_ADDR_LIST=NO bin/LINUX/gateway /tmp/gw.db
```

On a test host, with all 673 aliases on 8 simulated boards, the gateway used
about 43 MB and 20 threads.

## 4. Load

| Per cavity (demo waveforms, 4 × 4096 doubles at 10 Hz) | 1.3 MB/s |
|---|---|
| 29 cavities, all waveforms monitored | about 38 MB/s into the gateway |

Each board sends each waveform **once**, however many clients watch it. The
gateway fans the waveforms out over TLS. Give the machine network its own
interface (1 GbE is enough).

## 5. Tests

`make test` runs `tests/gateway_test.py` (47 checks). It uses the core's
client tools and test helpers. The test generates the TIFR LINAC
database and starts 8 simulated boards plus the gateway with SPVA. It checks:

- **Generator:** the generator itself, and that wrong links are rejected.
- **Connections:** all aliases connect, and board names are hidden.
- **Metadata:** units, limits and state strings come from the boards.
- **Reads:** board-side changes reach the aliases (value, enum state, waveform).
- **Writes:** puts reach the boards, and the boards' drive limits hold.
- **Alarms:** alarms pass through and clear.
- **Fan-out:** two clients of one alias both get each update.
- **Board loss:** only that board's aliases alarm, puts fail, and everything recovers when the board returns.
- **SPVA:** GET and PUT over TLS with an x509 client.

## 6. Next steps

- **SPVA in the PARAS client.** TIFRLinac (ParasQt) uses the PARAS client,
  which has no TLS yet.
- **Access control on the x509 identity (phase 3).** Which certificate may
  write which aliases (for example `LLRF_OPS` for setpoints, `LLRF_EXPERT` for
  RF control), and no writes at all to anything MPS-related.
- **NTNDArray aliases** (`ndarray` records).

## License

PARAS Software License Agreement ([LICENSE](LICENSE), holders in
[COPYRIGHT](COPYRIGHT)); every source file carries
`SPDX-License-Identifier: LicenseRef-PARAS`. Third-party software and what a
release needs: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
`make check-licenses` checks it (PARAS core 4.22.0 or later); `make dist` runs
the check and puts the core's licence (`notices/paras/`) and, when found,
paras-thirdparty's notices (`notices/thirdparty/`) into the archive.
