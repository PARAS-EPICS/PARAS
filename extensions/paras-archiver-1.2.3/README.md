<p align="center"><img src="docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# paras-archiver

The PARAS data archiver. It is its own project: a TOP of PARAS applications
built on the PARAS core libraries (core docs/APPS.md).

| Program | Role |
|---------|------|
| `paras-archiver` | Logs PVs (waveforms too) over CA or PVA to PostgreSQL, Redis, MongoDB, files or hybrid HDF5, spooling through outages |
| `paras-archive` | Retrieval CLI: history, values at a time, MASAR snapshots, restore to PVs, migration between backends |
| `paras-archive-service` | The same as a pvAccess RPC service, for the Python and Qt snapshot tools |
| `lib/LINUX/libParasArchiveClient.a` | The service client and restore, for C++/Qt GUIs (`tools/masar/qt/paras_archive_client.pri`; the ParasQt MasarViewer uses it) |

## Build

```sh
# make builds PARAS base (configure/RELEASE) first, as configure/CONFIG_SITE says:
# PARAS_BASE_CONFIG=config/ca_pva.config PARAS_BASE_OPTIONS=PARAS_PROTO_SPVA=y
# (CA + PVA + SPVA, the client, CAPVAServerDemo for the tests); PARAS_BASE_BUILD=NO to use base as it is.
make                          # bin/LINUX/paras-archiver, paras-archive, paras-archive-service
make test                     # unit, DBLayer (PostgreSQL/Redis if installed), archiver, retrieval, link checks
make -C ArchiverApp archiver-info        # which optional storage libraries were found
make dist                     # dist/paras-archiver-<version>-LINUX.tar.gz (static core)
```

The core location is in `configure/RELEASE`. Override it in
`configure/RELEASE.local` if needed. Optional storage libraries:

- MongoDB C++ driver: `ARCHIVER_MONGO_PREFIX`, `ARCHIVER_MONGO=n`
- HDF5: `ARCHIVER_HDF5_PREFIX`

PostgreSQL and Redis need no client library (`ARCHIVER_DB_POSTGRES`,
`ARCHIVER_DB_REDIS`).

## Layout

| Path | Contents |
|------|----------|
| `ArchiverApp/src/` | archiver, `DBLayer/` (storage backends), `Retrieval/` (CLI, RPC service, restore) |
| `ArchiverApp/test/` | C++ tests, `WaveformLoadGenerator` |
| `config/` | example configurations |
| `docs/` | `ARCHIVER.md` (step by step), `OperatorWorkBook.md` |
| `tools/` | `masar/` (Python and Qt snapshot tools), health check, waveform inspector |
| `tests/` | test scripts, test databases, stand-in headers for Qt, mongocxx and HDF5 |

Longer runs, not part of `make test`:

- `make -C ArchiverApp test-archiver-load`: `PARAS_LOAD_SECONDS=600` gives the 10-minute run
- `make -C ArchiverApp archiver-bench`
- `make -C ArchiverApp test-archiver-mongo`: needs the driver and a MongoDB

## License

PARAS Software License Agreement ([LICENSE](LICENSE), holders in
[COPYRIGHT](COPYRIGHT)); every source file carries
`SPDX-License-Identifier: LicenseRef-PARAS`. Third-party software and what a
release needs: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
`make check-licenses` checks it (PARAS core 4.22.0 or later); `make dist` runs
the check and puts the core's licence (`notices/paras/`) and, when found,
paras-thirdparty's notices (`notices/thirdparty/`) into the archive.
