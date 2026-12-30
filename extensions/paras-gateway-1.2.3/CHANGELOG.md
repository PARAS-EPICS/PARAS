# Changelog: paras-gateway

## [1.2.3] - 2026-12-30 (PARAS 5.11.0)

- Built and tested with PARAS 5.11.0. With 5.11.0 a never-processed record
  is `UDF INVALID` (as EPICS), and an alias passes that on; an alias whose
  upstream went from UDF INVALID to HIHI MAJOR kept HIHI after the value came
  back in range. PARAS 5.11.0 fixes that in the core (a device may lower and
  clear the alarm it raised); nothing changes in the gateway's code.
- `make_gateway_db.py --sim`: every record of a simulated board is processed
  at start (`PINI`); the phase read-backs and waveforms were not, and showed
  `UDF INVALID` through their aliases with PARAS 5.11.0.
- `tests/gateway_test.py`: the simulated board's `TEST:ALARM` is processed at
  start (PINI), and the test finds `tifrlinac.ini` in paras-apps next to this
  TOP (or `PARAS_APPS`), not in the core's old `tools/ParasQt`.

## [1.2.2] - 2026-12-24 (PARAS 5.7.0, paras-apps 1.0.0)

- The TIFR gateway db is generated from paras-apps' `Apps/TIFRLinac/tifrlinac.ini`:
  PARAS 5.7.0 no longer has `tools/ParasQt`. `PARAS_APPS` in
  `configure/CONFIG_SITE` names paras-apps (default `../paras-apps`, else the
  newest `../paras-apps-<version>`); with PARAS 5.6.4 or earlier the core's
  `tools/ParasQt` is still used. `TIFRLINAC_INI` still overrides both, and a
  missing INI now gives a clear message.

## [1.2.1] - 2026-12-16 (PARAS 5.0.4, paras-thirdparty 1.0.2)

- configure/ from PARAS 5.0.4: build from an installed PARAS (libraries only,
  as EPICS base's INSTALL_LOCATION). `PARAS_BASE_BUILD` now defaults to YES for
  a PARAS source tree and NO for an installed PARAS (`make install-base`).

## [1.2.0] - 2026-12-14 (PARAS core 5.0.0)

- For PARAS 5.0.0, which holds only PARAS-licensed code.
- configure/ from core 5.0.0 (the build runs from this TOP): configure/RELEASE
  names PARAS-5.0.0 and paras-thirdparty-1.0.0; `make` builds PARAS base for
  the target first (`PARAS_BASE_CONFIG ?= config/ca_pva.config`,
  `PARAS_BASE_OPTIONS ?= PARAS_PROTO_SPVA=y` in configure/CONFIG_SITE;
  `PARAS_BASE_BUILD=NO` to use base as it is); `TARGET=` (was `OS=`, still
  accepted). `make dist` puts the core's licence into `notices/paras/` and
  paras-thirdparty's notices into `notices/thirdparty/`.

## [1.1.0] - 2026-12-14 (PARAS core 4.22.0)

- Licence information: `LICENSE` and `COPYRIGHT` (the PARAS licence),
  `THIRD_PARTY_NOTICES.md` (what the program uses and what a release needs),
  an `SPDX-License-Identifier: LicenseRef-PARAS` line in every source file.
- configure/RULES_TOP from core 4.22: `make check-licenses`; `make dist` runs it
  and puts `LICENSE`, `COPYRIGHT`, `THIRD_PARTY_NOTICES.md` and the PARAS core's
  notices (`notices/paras/`) into the archive.

## [1.0.1] - 2026-12-10 (PARAS core 4.19.0)

- configure/: the core's 4.19 TOP rules (`LIBRARY`, `TESTPROD`, `TEST_TARGETS`;
  `make dist` archive named after the project); core 4.19 libraries.

## [1.0.0] - 2026-12-10 (PARAS core 4.18.0)

- First release as its own project: a TOP of PARAS applications (core 4.18,
  docs/APPS.md there) with `GatewayApp`. The program `gateway` is a PARAS IOC
  with the "Gateway" device support module.
- "Gateway" device support for ai, ao, bi, bo, longin, longout, mbbi, mbbo and
  waveform. Each alias mirrors one board PV:
  - one shared upstream monitor per alias;
  - metadata and alarms taken from the board;
  - puts complete only after the board has processed them;
  - INVALID/COMM while the board is disconnected, with automatic recovery.
- TIFR LINAC aliases generated from `tifrlinac.ini` and `tools/tifr_gateway.conf`:
  673 aliases on 8 boards.
- `iocBoot/iocGateway/st.cmd`; `make dist` for the gateway host;
  `make test` (47 checks).
