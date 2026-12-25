#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-PARAS
# -----------------------------------------------------------------------------
# Make an SD-card BOOT.BIN for ZynqMP without Vitis (open-source bootgen).
#
#   scripts/make-bootbin.sh [BOARD=bz10v2] [APP=app.elf] [FSBL=..] [PMUFW=pmufw.elf]
#                           [BIT=design.bit | BIT=none] [OUT=BOOT.BIN]
#
# With BOARD=<b> (default bz10v2) everything not given comes from the board:
#   FSBL  build-<b>/boot/fsbl.elf  (built by build-fsbl.sh if missing)
#   PMUFW the board's choice in paras-thirdparty zynqmp/vendor/<b>/boot.conf (PMUFW_DEFAULT=<file>),
#         else none.
#         BZ10V2: none - like the vendor's working Vitis image. The FSBL then
#         prints "PMU-FW is not running, certain applications may not be
#         supported." which is harmless here (vendor/bz10v2/pmufw.elf, the
#         Vitis qemu/ copy, hangs the 2025.2 FSBL on the BZ10V2).
#         ZCU216: vendor/zcu216/pmufw.elf, built in the same Vitis workspace
#         as its FSBL (as a Vitis boot image does). PMUFW=none leaves it out.
#   BIT   paras-thirdparty zynqmp/vendor/<b>/*.bit
#   APP   build-<b>/smoke_test.elf
#   OUT   build-<b>/boot/BOOT.BIN
#
#   scripts/make-bootbin.sh                                   # smoke test
#   scripts/make-bootbin.sh APP=../../build/FREERTOS_ZYNQMP_BZ10V2/PVAServerDemo
# Copy BOOT.BIN to the FAT32 first partition of the SD card, boot mode SD.
#
# The application is started by the FSBL on A53-0 at EL3 (no ATF/PMU
# handoff tricks), which is what the PARAS FreeRTOS port expects.
#
# The vendor boot files and bootgen come from this paras-thirdparty
# (scripts/thirdparty.sh: two folders up from here).
# bootgen: taken from PATH, otherwise built once by `make -C $PARAS_THIRDPARTY bootgen`
# (needs g++, make and OpenSSL headers: libssl-dev or openssl-devel).
# -----------------------------------------------------------------------------
set -euo pipefail
cd "$(dirname "$0")/.."
. scripts/thirdparty.sh

CALLER=$OLDPWD
BOARD=bz10v2 FSBL= PMUFW= BIT= APP= OUT=
for a in "$@"; do
  case "$a" in
    BOARD=*|FSBL=*|PMUFW=*|BIT=*|APP=*|OUT=*)
      k=${a%%=*}; v=${a#*=}
      # paths given relative to where the script was called from
      case "$k:$v" in BOARD:*|*:/*|BIT:none|PMUFW:none|*:) ;; *) v="$CALLER/$v" ;; esac
      printf -v "$k" '%s' "$v" ;;
    *) echo "unknown argument: $a"; exit 1 ;;
  esac
done

VENDOR=$TP_VENDOR/$BOARD
[ -d "$VENDOR" ] || { echo "no vendor boot files for BOARD=$BOARD in $TP_VENDOR"; exit 1; }
PMUFW_DEFAULT=
[ -f "$VENDOR/boot.conf" ] && . "$VENDOR/boot.conf"
if [ "$PMUFW" = none ]; then
  PMUFW=
elif [ -z "$PMUFW" ] && [ -n "$PMUFW_DEFAULT" ]; then
  PMUFW=$VENDOR/$PMUFW_DEFAULT
fi
[ -n "$BIT" ]   || BIT=$(ls "$VENDOR"/*.bit 2>/dev/null | head -1 || true)
[ "$BIT" = none ] && BIT=
[ -n "$APP" ]   || APP=build-$BOARD/smoke_test.elf
[ -n "$OUT" ]   || OUT=build-$BOARD/boot/BOOT.BIN
if [ -z "$FSBL" ]; then
  FSBL=build-$BOARD/boot/fsbl.elf
  [ -f "$FSBL" ] || BOARD=$BOARD scripts/build-fsbl.sh
fi
[ -z "$PMUFW" ] || [ -f "$PMUFW" ] || { echo "PMUFW=$PMUFW not found"; exit 1; }
for v in FSBL APP; do
  [ -n "${!v}" ] && [ -f "${!v}" ] || { echo "$v=<file> missing or not found (${!v:-unset})"; exit 1; }
done
[ -z "$BIT" ] || [ -f "$BIT" ] || { echo "BIT=$BIT not found"; exit 1; }

BOOTGEN=$(command -v bootgen || true)
if [ -z "$BOOTGEN" ]; then
  BOOTGEN=$TP_SRC/bootgen/build/bin/bootgen
  if [ ! -x "$BOOTGEN" ]; then
    echo "bootgen not found - building it in paras-thirdparty"
    make -C "$PARAS_THIRDPARTY" --no-print-directory bootgen
  fi
fi

abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
mkdir -p "$(dirname "$OUT")"
BIF="${OUT%.*}.bif"

{
  echo "the_ROM_image:"
  echo "{"
  echo "  [bootloader, destination_cpu=a53-0] $(abs "$FSBL")"
  [ -z "$PMUFW" ] || echo "  [pmufw_image] $(abs "$PMUFW")"
  [ -z "$BIT" ] || echo "  [destination_device=pl] $(abs "$BIT")"
  echo "  [destination_cpu=a53-0, exception_level=el-3] $(abs "$APP")"
  echo "}"
} > "$BIF"

echo "--- $BIF"; cat "$BIF"
"$BOOTGEN" -arch zynqmp -image "$BIF" -o "$OUT" -w on
ls -l "$OUT"
