#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-PARAS
# -----------------------------------------------------------------------------
# SD-card BOOT.BIN for the BZ10V2 with the PARAS Zephyr image.
#
#   west build -b bz10v2 Demo/PVAServerDemo/zephyr           (from the PARAS root)
#   $PARAS_THIRDPARTY/zephyr/scripts/make-bootbin.sh               # -> build/BOOT.BIN
#   $PARAS_THIRDPARTY/zephyr/scripts/make-bootbin.sh APP=other/zephyr.elf OUT=/tmp/BOOT.BIN
#
# Exactly the FreeRTOS board's boot image (it calls that script): the FSBL
# built from paras-thirdparty zynqmp/vendor/bz10v2, the vendor bitstream, and
# the application on A53-0 at EL3, no PMU firmware, no TF-A. Copy BOOT.BIN
# to the first (FAT32) partition of the SD card and boot in SD mode.
# Other arguments (FSBL=, BIT=, PMUFW=) are passed on unchanged.
# -----------------------------------------------------------------------------
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
APP=build/zephyr/zephyr.elf
OUT=build/BOOT.BIN
PASS=()
for a in "$@"; do
  case "$a" in
    APP=*) APP=${a#APP=} ;;
    OUT=*) OUT=${a#OUT=} ;;
    *) PASS+=("$a") ;;
  esac
done
[ -f "$APP" ] || { echo "no $APP: build first (west build -b bz10v2 <PARAS>/Demo/PVAServerDemo/zephyr -- -DPARAS_THIRDPARTY=<paras-thirdparty>)"; exit 1; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
mkdir -p "$(dirname "$OUT")"
exec "$HERE/../../zynqmp/scripts/make-bootbin.sh" BOARD=bz10v2 \
    APP="$(abs "$APP")" OUT="$(abs "$OUT")" ${PASS[@]+"${PASS[@]}"}
