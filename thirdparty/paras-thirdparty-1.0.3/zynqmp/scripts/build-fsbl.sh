#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-PARAS
# -----------------------------------------------------------------------------
# Build the ZynqMP FSBL for a board WITHOUT Vitis, from the "zynqmp_fsbl"
# folder of a Vitis platform (it already holds the FSBL sources, the board's
# psu_init.c and the pre-built FSBL BSP libraries in zynqmp_fsbl_bsp/lib).
#
#   scripts/build-fsbl.sh                       # BZ10V2 (paras-thirdparty zynqmp/vendor/bz10v2)
#                                               #   -> build-bz10v2/boot/fsbl.elf
#   BOARD=zcu216 scripts/build-fsbl.sh          # ZCU216 (paras-thirdparty zynqmp/vendor/zcu216)
#   BOARD=<b> scripts/build-fsbl.sh             # zynqmp/vendor/<b>/zynqmp_fsbl there
#
# Both Vitis layouts are accepted:
#   unified / SDT (2023.2+):  zynqmp_fsbl_bsp/{include,lib,Xilinx.spec},
#                             lscript_a53.ld, xfsbl_translation_table_a53_64.S
#   classic (XSCT, <=2023.1): zynqmp_fsbl_bsp/psu_cortexa53_0/{include,lib},
#                             lscript.ld, xfsbl_translation_table.S
#   scripts/build-fsbl.sh <vitis-platform>/zynqmp_fsbl [out-dir]   # any platform
#
# The vendor folder is only read, never modified (the generated psu_init.h
# tweak Vitis does is applied to a copy).
# Needs aarch64-none-elf-gcc on PATH.
# -----------------------------------------------------------------------------
set -euo pipefail

TOP=$(cd "$(dirname "$0")/.." && pwd)
. "$TOP/scripts/thirdparty.sh"
BOARD=${BOARD:-bz10v2}
SRC=${1:-$TP_VENDOR/$BOARD/zynqmp_fsbl}
OUT=${2:-$TOP/build-$BOARD/boot}
SRC=$(cd "$SRC" && pwd)
BSP="$SRC/zynqmp_fsbl_bsp"
CROSS=${CROSS:-aarch64-none-elf-}

[ -f "$SRC/xfsbl_main.c" ] || { echo "$SRC: not an FSBL folder"; exit 1; }

if [ -d "$BSP/psu_cortexa53_0/lib" ]; then      # classic Vitis (XSCT)
  BSPINC="$BSP/psu_cortexa53_0/include"
  BSPLIB="$BSP/psu_cortexa53_0/lib"
  # Classic Vitis builds this into the Xilinx GCC; with another
  # aarch64-none-elf-gcc the same spec keeps newlib's crt0 out (the BSP's
  # boot.S / xil-crt0 start the FSBL). Same content as the unified BSP's.
  mkdir -p "$OUT"
  printf '%s\n' '*startfile:' \
    '%:if-exists(crti%O%s) %:if-exists(crtbegin%O%s) %:if-exists(crtinit%O%s)' \
    > "$OUT/Xilinx.spec"
  SPEC="-specs=$(cd "$OUT" && pwd)/Xilinx.spec"
  DEFS="-DARMA53_64"
  TTABLE=xfsbl_translation_table.S
else                                            # unified Vitis (SDT)
  BSPINC="$BSP/include"
  BSPLIB="$BSP/lib"
  SPEC="-specs=$BSP/Xilinx.spec"
  DEFS="-DSDT -DARMA53_64"
  TTABLE=xfsbl_translation_table_a53_64.S
fi
[ -d "$BSPLIB" ] || { echo "$BSPLIB missing (open/build the platform once in the vendor tool, or copy it)"; exit 1; }
command -v ${CROSS}gcc >/dev/null || { echo "${CROSS}gcc not on PATH"; exit 1; }

mkdir -p "$OUT/obj" "$OUT/src"
OUT=$(cd "$OUT" && pwd)

# Private copy of the sources (psu_init.h needs xfsbl_hw.h, as Vitis' CMake adds).
cp "$SRC"/*.c "$SRC"/*.h "$SRC"/*.S "$OUT/src/"
grep -q '"xfsbl_hw.h"' "$OUT/src/psu_init.h" ||
  sed -i '1i #include "xfsbl_hw.h"\n' "$OUT/src/psu_init.h"

# A53 FSBL: unified Vitis has lscript_a53.ld (its lscript.ld is the R5 one);
# a classic A53 FSBL platform has only lscript.ld, for the A53.
LSCRIPT="$SRC/lscript_a53.ld"
[ -f "$LSCRIPT" ] || LSCRIPT="$SRC/lscript.ld"

# Same flags as the vendor build, minus LTO: the BSP archives are "fat" LTO
# objects from the vendor GCC, so we link their regular code and avoid any
# LTO byte-code version mismatch with a different GCC release.
# Without LTO the full FSBL is a few KB too big for its OCM region, so the
# boot modes we do not use are left out (SD boot stays). Override with
#   FSBL_OPTS="" scripts/build-fsbl.sh ...        (everything in)
FSBL_OPTS=${FSBL_OPTS--DFSBL_NAND_EXCLUDE_VAL=1U -DFSBL_QSPI_EXCLUDE_VAL=1U -DFSBL_USB_EXCLUDE_VAL=1U -DFSBL_TPM_EXCLUDE_VAL=1U}

CFLAGS="$DEFS $FSBL_OPTS -Os -ffunction-sections -fdata-sections -mcpu=cortex-a53 \
        $SPEC -I$OUT/src -I$BSPINC -fno-lto -w"

OBJS=()
for f in "$OUT"/src/*.c "$OUT"/src/xfsbl_exit.S "$OUT"/src/$TTABLE; do
  o="$OUT/obj/$(basename "${f%.*}").o"
  ${CROSS}gcc $CFLAGS -c "$f" -o "$o"
  OBJS+=("$o")
done

# The libraries this BSP has (classic: no xilstandalone; xilfpga for the PL).
LIBS=""
for l in xilpm xil xiltimer xilffs xilsecure xilfpga xilstandalone; do
  [ -f "$BSPLIB/lib$l.a" ] && LIBS="$LIBS,-l$l"
done

${CROSS}gcc -mcpu=cortex-a53 $SPEC -fno-lto -Os -n \
  -Wl,--gc-sections -T"$LSCRIPT" -L"$BSPLIB" \
  "${OBJS[@]}" \
  -Wl,--start-group$LIBS,-lgcc,-lc,--end-group \
  -Wl,-Map,"$OUT/fsbl.map" -o "$OUT/fsbl.elf"

${CROSS}size "$OUT/fsbl.elf"
echo "FSBL: $OUT/fsbl.elf"
