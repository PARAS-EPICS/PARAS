<p align="center"><img src="docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# paras-gateway third-party notices

paras-gateway is under the PARAS Software License Agreement (`LICENSE`,
holders in `COPYRIGHT`; SPDX `LicenseRef-PARAS`). Every source file says so
in its `SPDX-License-Identifier:` line; `make check-licenses` checks it, and
`make dist` runs that check first.

| Part | Licence | In the release archive (`make dist`) | What it needs |
|---|---|---|---|
| PARAS core (libraries, linked statically into `bin/<OS>/gateway`) | PARAS licence (the core holds no third-party code) | `notices/paras/` (LICENSE, COPYRIGHT) | nothing more: `make dist` copies them from the core |
| OpenSSL 3 (Secure PVA, when the core is built with `PARAS_PROTO_SPVA=y`) | Apache-2.0 | not included: the operating system's shared library | nothing, unless you ship OpenSSL yourself |
| Python 3 (tools/make_gateway_db.py, tests) | PSF licence | not included | nothing |

Giving a gateway release (or the source) to someone outside your
organisation: send the whole archive, which already holds `LICENSE`,
`COPYRIGHT`, this file and `notices/paras/` (and `notices/thirdparty/` when
the core was built with paras-thirdparty). Secure PVA builds contain
encryption: see "Export control" in paras-thirdparty's notices.
