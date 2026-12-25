#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-PARAS
# -----------------------------------------------------------------------------
# Build the platform (FreeRTOS + FreeRTOS+TCP + Xilinx BSP libraries) and the
# smoke test.
#
#   scripts/build.sh                                   # QEMU zcu102 -> build-qemu/
#   BOARD=bz10v2 scripts/build.sh                      # BZ10V2 board -> build-bz10v2/
#   BOARD=zcu216 scripts/build.sh                      # ZCU216 board -> build-zcu216/
#   scripts/build.sh -DPARAS_CNTFRQ_HZ=100000000       # extra cmake options
#
# Run through paras-thirdparty's Makefile: make platform BOARD=<board>.
# PARAS base is then built against this build (ZYNQMP_PLATFORM=<it>), normally
# by an application TOP (its configure/RELEASE names PARAS and paras-thirdparty).
#
# Needs aarch64-none-elf-gcc on PATH (Arm GNU Toolchain or xPack).
# -----------------------------------------------------------------------------
set -euo pipefail
cd "$(dirname "$0")/.."

command -v aarch64-none-elf-gcc >/dev/null ||
  { echo "aarch64-none-elf-gcc not on PATH"; exit 1; }

../scripts/fetch.sh     # into paras-thirdparty/src: clones once; (re)applies patches every time

BOARD=${BOARD:-qemu-zcu102}
[ -d "bsp/$BOARD" ] || { echo "no bsp/$BOARD"; exit 1; }

# Board presets (each can still be overridden by env or -D options)
BOARD_OPTS=()
case "$BOARD" in
  qemu-zcu102)
    BUILD=${BUILD:-build-qemu}; QEMU=${QEMU:-ON}; GEM=${GEM:-0} ;;
  bz10v2)
    # Values from the vendor platform (test3.xsa): GEM3, 33.333 MHz counter,
    # static IP like the vendor echo server.
    BUILD=${BUILD:-build-bz10v2}; QEMU=${QEMU:-OFF}; GEM=${GEM:-3}
    BOARD_OPTS=(-DPARAS_CNTFRQ_HZ=${CNTFRQ:-33333000}) ;;
  zcu216)
    # Values from the ZCU216 Vitis platform (design_1_wrapper.xsa): GEM3,
    # TI DP83867 PHY, 99.999001 MHz counter, static IP 192.168.1.20.
    BUILD=${BUILD:-build-zcu216}; QEMU=${QEMU:-OFF}; GEM=${GEM:-3}
    BOARD_OPTS=(-DPARAS_CNTFRQ_HZ=${CNTFRQ:-99999001}) ;;
  *)
    BUILD=${BUILD:-build-$BOARD} ;;
esac
# Network: board default (bsp/<board>/xparameters.h) unless NET_* is given.
# Always passed, so an old CMake cache cannot keep a previous address.
BOARD_OPTS+=(-DPARAS_NET_IP=${NET_IP:-} -DPARAS_NET_MASK=${NET_MASK:-}
             -DPARAS_NET_GW=${NET_GW:-} -DPARAS_NET_MAC=${NET_MAC:-})
GENERATOR=$(command -v ninja >/dev/null && echo Ninja || echo "Unix Makefiles")

cmake -S . -B "$BUILD" -G "$GENERATOR" \
  -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-none-elf.cmake \
  -DCMAKE_BUILD_TYPE=${BUILD_TYPE:-Debug} \
  -DPARAS_BOARD=$BOARD \
  -DPARAS_QEMU=${QEMU:-OFF} \
  -DPARAS_GEM_INDEX=${GEM:-0} \
  "${BOARD_OPTS[@]}" \
  "$@"

cmake --build "$BUILD" -j

echo
if [ "$BOARD" = qemu-zcu102 ]; then
  echo "Smoke test:  scripts/run-qemu.sh $BUILD/smoke_test.elf"
else
  echo "Smoke test:  scripts/make-bootbin.sh FSBL=... PMUFW=... BIT=... APP=$BUILD/smoke_test.elf OUT=$BUILD/boot/BOOT.BIN"
fi
echo "Platform:    $(cd "$BUILD" && pwd)  (ZYNQMP_PLATFORM for PARAS base; an App TOP passes it)"
