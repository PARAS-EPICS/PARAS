<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS and third-party code

PARAS is built and distributed under the PARAS Software License Agreement
(`LICENSE`, holders in `COPYRIGHT`; SPDX `LicenseRef-PARAS`). Since 5.0.0 the
PARAS tree contains **only** PARAS-licensed files: every source file starts
with `SPDX-License-Identifier: LicenseRef-PARAS`, and `make check-licenses`
(run by `check-configs` and `make dist`) refuses any other licence and any
download of third-party code.

Everything else is a separate package or project:

| Package | Holds | Licences |
|---|---|---|
| **paras-thirdparty** | The FreeRTOS ZynqMP platform build (CMake, board BSP descriptions, `port/` glue, QEMU and BOOT.BIN scripts), the Zephyr BZ10V2 boards, board vendor boot files (BZ10V2, ZCU216), the embeddedsw-derived GEM handler, the FreeRTOS+TCP patch, the downloads (embeddedsw, FreeRTOS+TCP, Mbed TLS, bootgen) and the third-party notices with all licence texts | MIT, Apache-2.0, FatFs, BSD-3-Clause, vendor terms; its glue under the PARAS licence |
| **paras-tutorials** | The tutorials with Linux kernel modules (IrqTutorialApp, DmaTutorialApp) | IOCs: PARAS licence; kernel modules: GPL-2.0 |
| paras-gateway, paras-archiver | Applications (TOPs of Apps) | PARAS licence |

## Using paras-thirdparty

PARAS base does not look for it. An App TOP names it next to PARAS: in a
PARAS site through `RELEASE.site` (written by `./setup.sh`), which the TOP
reads by itself, or in `configure/RELEASE.local`:

    PARAS            = /path/to/base/current
    PARAS_THIRDPARTY = /path/to/thirdparty/paras-thirdparty-1.0.3

and `make` in the TOP fetches nothing itself but builds, when missing, the
platform there (`make -C $(PARAS_THIRDPARTY) platform BOARD=...`, which
fetches the sources once) and passes base what it needs: `ZYNQMP_PLATFORM`
for a board target, `MBEDTLS_DIR` for Secure PVA with Mbed TLS on Linux.
Building base by hand, give the same on the command line.

| Needs paras-thirdparty | Without it |
|---|---|
| FreeRTOS ZynqMP (platform, images, `BOOT.BIN`, QEMU), Zephyr BZ10V2 | Linux builds with OpenSSL or without Secure PVA, CA/PVA tests, the framework, paras-apps (whose licence dialog then says where to get the notices; a paras-apps deploy carries its own `notices/`) |
| Secure PVA with Mbed TLS (`PARAS_TLS_BACKEND=mbedtls`, the RTOS default) | |

A board image's `bin/<target>/<ioc>.boot/notices/` holds PARAS's `LICENSE`
and `COPYRIGHT`, the TOP's licence files and paras-thirdparty's notices and
licence texts. Give that folder with every image.

## Giving PARAS to others

- **PARAS** (source tarball, libraries, Linux programs): only the PARAS
  licence applies; `LICENSE` and `COPYRIGHT` are in the tarball and in
  `<prefix>/share/doc/paras` after `make install`.
- **paras-thirdparty**: follow its `THIRD_PARTY_NOTICES.md`. The board vendor
  files need the vendor's written permission before they go outside the
  projects that own the boards.
- **Board images**: with the `notices/` folder.
- **Application TOPs** (`make dist`): the archive carries the TOP's licence
  files and PARAS's in `notices/paras/` (and paras-thirdparty's notices in
  `notices/thirdparty/` when `configure/RELEASE` names paras-thirdparty).

## Adding a dependency

Code that is not PARAS's own goes into paras-thirdparty (its `zynqmp/`
folders, or a download in its `scripts/fetch.sh`), with an entry in its
`THIRD_PARTY_NOTICES.md` and the licence text in its `licenses/`; `make check`
there verifies it. App TOPs refer to it through `PARAS_THIRDPARTY` in
`configure/RELEASE`; base only through the paths it is given.
