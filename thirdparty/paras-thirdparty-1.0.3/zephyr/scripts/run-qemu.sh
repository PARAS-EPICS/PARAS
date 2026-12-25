#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-PARAS
# -----------------------------------------------------------------------------
# Run the PARAS Zephyr image built for bz10v2_qemu on QEMU xlnx-zcu102.
#
#   west build -b bz10v2_qemu Demo/PVAServerDemo/zephyr      (from the PARAS root)
#   $PARAS_THIRDPARTY/zephyr/scripts/run-qemu.sh                   # build/zephyr/zephyr.elf
#   $PARAS_THIRDPARTY/zephyr/scripts/run-qemu.sh path/to/zephyr.elf
#   Quit: Ctrl-A then X
#
# Same QEMU set-up as the PARAS FreeRTOS build (it calls that script): A53-0
# at EL3 (secure=on), GEM0 on QEMU user networking 10.0.3.0/24 (guest
# 10.0.3.15), PVA forwarded from the host (EPICS=1, the default here):
#   host tcp HOST_PVA_TCP (5075) and udp HOST_PVA_UDP (5076) -> guest 5075/5076
# Change the host ports if a local IOC holds them:
#   HOST_PVA_TCP=15075 HOST_PVA_UDP=15076 $PARAS_THIRDPARTY/zephyr/scripts/run-qemu.sh
# A client on the host then uses EPICS_PVA_ADDR_LIST=127.0.0.1:<HOST_PVA_UDP>.
# -----------------------------------------------------------------------------
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
ELF=${1:-build/zephyr/zephyr.elf}
[ -f "$ELF" ] || { echo "no $ELF: build first (west build -b bz10v2_qemu <PARAS>/Demo/PVAServerDemo/zephyr -- -DPARAS_THIRDPARTY=<paras-thirdparty>)"; exit 1; }
EPICS=${EPICS:-1} exec "$HERE/../../zynqmp/scripts/run-qemu.sh" "$ELF"
