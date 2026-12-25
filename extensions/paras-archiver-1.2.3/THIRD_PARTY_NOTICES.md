<p align="center"><img src="docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# paras-archiver third-party notices

paras-archiver is under the PARAS Software License Agreement (`LICENSE`,
holders in `COPYRIGHT`; SPDX `LicenseRef-PARAS`). Every source file says so
in its `SPDX-License-Identifier:` line; `make check-licenses` checks it, and
`make dist` runs that check first.

| Part | Licence | In the release archive (`make dist`) | What it needs |
|---|---|---|---|
| PARAS core (libraries, linked statically into the programs) | PARAS licence (the core holds no third-party code) | `notices/paras/` (LICENSE, COPYRIGHT) | nothing more: `make dist` copies them from the core |
| MongoDB C++ driver (mongocxx, bsoncxx) and C driver (libmongoc, libbson), optional | Apache-2.0 | not included: installed on the archiver host from its own package, linked dynamically | nothing, unless you ship the driver; then include its LICENSE and NOTICE files |
| HDF5, optional | HDF5 licence (BSD-3-Clause style, The HDF Group) | not included: the system's library, linked dynamically | nothing, unless you ship HDF5; then include its COPYING file |
| PostgreSQL and Redis access | own protocol clients in `ArchiverApp/src/DBLayer` (PARAS licence); no client library | - | - |
| MongoDB server, PostgreSQL server, Redis server | their own licences (SSPL for MongoDB) | not included; separate services | when you install or redistribute them, follow their terms |
| Python 3, numpy (tests and tools) | PSF licence; BSD-3-Clause | not included | nothing |

The stand-in headers in `tests/mongostub`, `tests/hdf5stub` and
`tests/qtstub` are written for PARAS (they only declare the part of those
APIs the archiver uses, for compile checks) and are under the PARAS licence.

Giving an archiver release to someone outside your organisation: send the
whole archive, which already holds `LICENSE`, `COPYRIGHT`, this file and
`notices/paras/`.
