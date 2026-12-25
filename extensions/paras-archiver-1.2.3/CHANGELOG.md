# Changelog: paras-archiver

## [1.2.3] - 2026-12-25 (PARAS 5.9.0)

- Test databases in `tests/db/` (`ca_e2e.db`, `group_llrf.db`), as PARAS
  5.9.0 keeps every `.db` in a `db/` folder; tests and docs use the new path.

## [1.2.2] - 2026-12-24 (PARAS 5.7.0, paras-apps 1.0.0)

- MasarViewer is in paras-apps since PARAS 5.7.0 (no longer `tools/ParasQt` in
  PARAS). `check-masar-viewer` finds it through `PARAS_APPS` in
  `configure/CONFIG_SITE` (default `../paras-apps`, else the newest
  `../paras-apps-<version>`), or in an older PARAS's `tools/ParasQt`.
- `tools/masar/qt/paras_archive_client.pri` also takes the headers of an
  installed PARAS (`include/paras/Client`, `include/paras/IOC`); the README
  shows how a paras-apps application includes it.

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
- ArchiverApp/Makefile: core paths per `$(TARGET)`.

## [1.1.0] - 2026-12-14 (PARAS core 4.22.0)

- Licence information: `LICENSE` and `COPYRIGHT` (the PARAS licence),
  `THIRD_PARTY_NOTICES.md` (what the program uses and what a release needs),
  an `SPDX-License-Identifier: LicenseRef-PARAS` line in every source file.
- configure/RULES_TOP from core 4.22: `make check-licenses`; `make dist` runs it
  and puts `LICENSE`, `COPYRIGHT`, `THIRD_PARTY_NOTICES.md` and the PARAS core's
  notices (`notices/paras/`) into the archive.

## [1.0.0] - 2026-12-10 (PARAS core 4.19.0)

- First release as its own project, moved out of the PARAS core (it was
  `Archiver/`, `tools/masar` and the archiver tests there until 4.18.0; core 4.19.0 is the first without it).
  - Built on the core libraries, with no behaviour change.
  - `make` builds `paras-archiver`, `paras-archive`, `paras-archive-service` and
    `lib/LINUX/libParasArchiveClient.a`.
  - `make test` runs the archiver tests, unchanged.
  - `make dist` produces a deployable archive.
- The MASAR tools find this TOP's programs in `bin/LINUX` without `PARAS_BIN`.
