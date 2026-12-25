<p align="center"><img src="docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS third-party notices (paras-thirdparty)

PARAS itself contains only code under the PARAS Software License Agreement
(SPDX `LicenseRef-PARAS`). Everything else that PARAS builds use is in this
package, **paras-thirdparty**, next to the PARAS tree (PARAS finds it through
`PARAS_THIRDPARTY`, default `../paras-thirdparty`). The full licence texts
are in [`licenses/`](licenses/).

| Folder | What | Licence |
|---|---|---|
| `zynqmp/vendor/bz10v2`, `zynqmp/vendor/zcu216` | Board vendor boot files: FSBL sources and pre-built BSP, bitstream, `psu_init`, PMU firmware | board vendor's terms and the AMD/Xilinx EULA; FSBL sources MIT (section 4) |
| `zynqmp/port/xemacps_intr_paras.c` | GEM interrupt handler, a changed copy of the embeddedsw one | MIT, Xilinx/AMD copyright (section 3) |
| `zynqmp/patches/` | FreeRTOS+TCP patch (JL2121 PHY for the BZ10V2) | MIT, like FreeRTOS+TCP (section 2) |
| `src/` (downloaded by `make fetch`, not in the package) | embeddedsw, FreeRTOS+TCP, Mbed TLS; bootgen (`make bootgen`) | sections 1 to 3, 9 |
| `docs/reference/6. Database Definition.pdf` | EPICS Application Developer's Guide, database definition chapter (reference for PARAS's .db/.dbd syntax) | EPICS Open License (section 8) |
| `scripts/`, `Makefile` | The package's own build (download, bootgen, notices) | PARAS licence (`LICENSE`) |

**Which parts end up where**

| Where | Third-party code in it |
|---|---|
| Board image (`BOOT.BIN`, FreeRTOS ZynqMP) | FreeRTOS kernel, FreeRTOS+TCP, Xilinx embeddedsw (drivers, BSP, FSBL with FatFs), the GEM handler above, board vendor files (bitstream, `psu_init`), Mbed TLS (with `PARAS_PROTO_SPVA=y`), newlib and the GCC runtime |
| PARAS on Linux | OpenSSL (system library, with `PARAS_PROTO_SPVA=y`); Mbed TLS only with `PARAS_TLS_BACKEND=mbedtls` |
| ParasQt applications | Qt (QtCore, QtGui, QtWidgets) |
| Tools used only to build or test | bootgen, QEMU, EPICS Base, PVXS and its Secure PVA tools (pvacms, authnstd, pvxcert), Python packages |

`make ... zynqmp-bootbin` in PARAS writes `notices/` next to `BOOT.BIN`:
PARAS's `LICENSE` and `COPYRIGHT`, this file, `licenses/` and the newlib
licence files of the toolchain (`make notices OUT=<dir>` here). Give that
folder to everyone who gets the image.

---

## 1. Mbed TLS 3.6

- Used for: TLS 1.3 of Secure PVA on the boards (`PARAS_TLS_BACKEND=mbedtls`).
- Source: https://github.com/Mbed-TLS/mbedtls (tag `v3.6.8`), unmodified,
  in `src/mbedtls`. PARAS supplies its own configuration file and platform
  hooks (in the PARAS tree, PARAS licence); no Mbed TLS file is changed.
- Copyright The Mbed TLS Contributors.
- Licence: Apache-2.0 OR GPL-2.0-or-later. **PARAS uses it under
  Apache-2.0.** Text: `licenses/mbedtls-LICENSE.txt`, `licenses/Apache-2.0.txt`.

## 2. FreeRTOS kernel and FreeRTOS+TCP

- Used for: the RTOS and the TCP/IP stack of the ZynqMP boards.
- Source: the FreeRTOS kernel as shipped in Xilinx embeddedsw
  (`ThirdParty/bsp/freertos10_xilinx`), FreeRTOS+TCP from
  https://github.com/FreeRTOS/FreeRTOS-Plus-TCP (tag `V4.4.2`), both in
  `src/`. The patch in `zynqmp/patches/` changes FreeRTOS+TCP files and is
  under the same MIT licence.
- Copyright (C) Amazon.com, Inc. or its affiliates. All Rights Reserved.
- Licence: MIT. Text: `licenses/MIT-FreeRTOS.txt`.

## 3. Xilinx / AMD embeddedsw

- Used for: standalone drivers (GEM, UART, GIC, timers, RTC ...), the BSP
  and the FSBL of the ZynqMP boards.
- Source: https://github.com/Xilinx/embeddedsw (tag `xilinx_v2026.2`) in
  `src/embeddedsw`, and the FSBL sources in `zynqmp/vendor/<board>/zynqmp_fsbl`.
- Copyright (c) Xilinx, Inc.; Copyright (c) Advanced Micro Devices, Inc.
- Licence: MIT (SPDX header in each file). Only MIT files are used. Text:
  `licenses/MIT-Xilinx-embeddedsw.txt`.
- `zynqmp/port/xemacps_intr_paras.c` is a changed copy of the embeddedsw GEM
  interrupt handler and stays under MIT with Xilinx/AMD's copyright (its
  header says so).
- FatFs (ChaN), inside the Xilinx `xilffs` library, is linked into the FSBL
  to read the SD card, so it is part of every `BOOT.BIN`. Licence: FatFs's
  own 1-clause BSD-style licence. Text: `licenses/FatFs-ChaN.txt`.

## 4. Board vendor files (BZ10V2, ZCU216)

- Files: `zynqmp/vendor/bz10v2/test3.bit`, the generated `psu_init.c/.h`,
  the pre-built FSBL BSP, `hw/*`, `pmufw.elf`; the matching files under
  `zynqmp/vendor/zcu216`.
- These come from the board vendor's Vitis platform and are subject to the
  board vendor's terms and the AMD/Xilinx End User License Agreement
  (distributable components only for use on AMD/Xilinx devices).
- The pre-built FSBL BSPs also contain headers of other open-source code,
  each with its licence in the file: lwIP (BSD-3-Clause, Swedish Institute
  of Computer Science; `licenses/BSD-3-Clause-lwIP.txt`), libmetal
  (BSD-3-Clause, Linaro) and the video-timing headers `xvidc_*` (BSD-style).
  They are only compiled against; the FSBL links none of them except FatFs
  (section 3).
- **Before giving this package or a BOOT.BIN to anyone outside the projects
  that own the boards, get the board vendor's written permission.** PARAS
  itself can be given without it.

## 5. newlib and the GCC runtime (aarch64-none-elf toolchain)

- Used for: the C library (newlib) and the C/C++ runtime (libgcc,
  libstdc++) linked into the board image.
- libgcc and libstdc++: GPL-3.0 with the GCC Runtime Library Exception; the
  exception allows linking them into any program without the program
  becoming GPL.
- newlib: a collection of BSD-style and similar permissive licences, listed
  in the toolchain's `COPYING.NEWLIB` and `COPYING.LIBGLOSS`.
  `make notices` copies them from the toolchain.

## 6. OpenSSL 3 (Linux)

- Used for: Secure PVA on Linux (`PARAS_TLS_BACKEND=openssl`), as the
  operating system's shared library.
- Licence: Apache-2.0. Not distributed with PARAS.

## 7. Qt (ParasQt)

- Used for: the ParasQt operator applications (TIFRLinac, RFControl,
  LEHIPA, MasarViewer ...). Modules: QtCore, QtGui, QtWidgets only.
- Copyright (C) The Qt Company Ltd. and other contributors.
- Licence: LGPL-3.0 (open-source Qt). ParasQt links Qt dynamically; when you
  give someone a ParasQt program, give them this notice, `licenses/LGPL-3.0.txt`
  and `licenses/GPL-3.0.txt`, and tell them which Qt version it uses so they
  can use another build of it. The PARAS badge in every ParasQt window opens a
  licence dialog that shows these texts when it finds this package
  (`PARAS_THIRDPARTY`, or `notices/` next to the program). Do not add GPL-only
  Qt modules (Qt Charts, Qt Data Visualization, Qt Virtual Keyboard):
  `make check-licenses` in PARAS refuses them.

## 8. EPICS Base, PVXS and Secure PVA (not part of PARAS)

- PARAS implements Channel Access, pvAccess and Secure PVA itself and
  contains no EPICS Base or PVXS code. It follows the published protocols
  and, for Secure PVA, the conventions of PVXS (certificate identifiers, the
  certificate-status extension OID 1.3.6.1.4.1.37427.1, PVACMS status PVs)
  so that EPICS clients and PVACMS work with it. We thank the EPICS
  collaboration and the PVXS and Secure PVA authors.
- `docs/reference/6. Database Definition.pdf` is a chapter of the EPICS
  Application Developer's Guide (UChicago Argonne LLC and others), under the
  EPICS Open License; kept here as a reference for the .db/.dbd syntax PARAS
  reads.
- The tools used next to PARAS (pvacms, authnstd, pvxcert, pvxget,
  caget ...) are separate programs: EPICS Base is under the EPICS Open
  License, PVXS under the BSD-3-Clause licence, libevent (used by PVXS)
  under BSD-3-Clause. If you redistribute them, include their own LICENSE
  files.

## 9. Build and test tools (not distributed)

- bootgen (https://github.com/Xilinx/bootgen): Apache-2.0. Built in
  `src/bootgen` (`make bootgen`) only to make `BOOT.BIN`.
- QEMU: GPL-2.0. Used to run the board image in tests.
- Python packages used by tests and tools (`cryptography` ...): their own
  licences.

## 10. Other operating-system targets

Only when you build PARAS for them, and fetched or installed separately:
Zephyr (Apache-2.0), µC/OS-III (Apache-2.0), RTEMS 7 (mostly
BSD-2-Clause; check the RTEMS licence notices of the release you use).

## 11. GPL code of the PARAS tutorials

The tutorials that need a Linux kernel module are the paras-tutorials TOP;
their modules are GPL-2.0, as Linux requires, and their notices are in that
TOP. PARAS itself contains no GPL code.

---

## Export control

PARAS images built with `PARAS_PROTO_SPVA=y` contain encryption (Mbed TLS).
Shipping such images or boards to another country can need export
paperwork (India's SCOMET list; the US EAR for US-origin parts). Ask your
institute's export or IPR office before such a shipment.

*This file lists the licences as the PARAS maintainers understand them. It
is not legal advice.*
