#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-PARAS
# -----------------------------------------------------------------------------
# Download the open-source code PARAS builds use (pinned versions) into src/:
#
#   embeddedsw  xilinx_v2026.2  Xilinx standalone BSP, GIC/GEM/UART drivers,
#                               Xilinx FreeRTOS kernel (V10.6.1) + Cortex-A53 port,
#                               A53 linker-script template                (MIT)
#   FreeRTOS-Plus-TCP  V4.4.2   TCP/IP stack + xilinx_ultrascale GEM driver (MIT)
#   mbedtls     v3.6.8          TLS 1.3 for Secure PVA (Apache-2.0)
#
# then apply zynqmp/patches (JL2121 PHY for the BZ10V2). Idempotent.
# bootgen is fetched by `make bootgen` when a BOOT.BIN is made.
#   make fetch          (or scripts/fetch.sh)
# Only the needed directories of embeddedsw are checked out (sparse clone).
# -----------------------------------------------------------------------------
set -euo pipefail
cd "$(dirname "$0")/.."
PATCHES=$PWD/zynqmp/patches
mkdir -p src
cd src

ESW_TAG=${ESW_TAG:-xilinx_v2026.2}
TCP_TAG=${TCP_TAG:-V4.4.2}
MBEDTLS_TAG=${MBEDTLS_TAG:-v3.6.8}

if [ ! -d embeddedsw ]; then
  git clone --depth 1 --branch "$ESW_TAG" --filter=blob:none --sparse \
      https://github.com/Xilinx/embeddedsw.git embeddedsw
  git -C embeddedsw sparse-checkout set \
      lib/bsp/standalone/src \
      XilinxProcessorIPLib/drivers/scugic \
      XilinxProcessorIPLib/drivers/emacps \
      XilinxProcessorIPLib/drivers/uartps \
      ThirdParty/bsp/freertos10_xilinx \
      scripts/linker_files
fi

if [ ! -d FreeRTOS-Plus-TCP ]; then
  git clone --depth 1 --branch "$TCP_TAG" \
      https://github.com/FreeRTOS/FreeRTOS-Plus-TCP.git FreeRTOS-Plus-TCP
fi

if [ ! -d mbedtls ]; then
  # The framework submodule holds scripts only; the library builds without it.
  git clone --depth 1 --branch "$MBEDTLS_TAG" https://github.com/Mbed-TLS/mbedtls.git mbedtls
fi

for p in "$PATCHES"/freertos-plus-tcp-*.patch; do
  [ -f "$p" ] || continue
  if git -C FreeRTOS-Plus-TCP apply --check "$p" 2>/dev/null; then
    git -C FreeRTOS-Plus-TCP apply "$p" && echo "applied $(basename "$p")"
  elif git -C FreeRTOS-Plus-TCP apply --reverse --check "$p" 2>/dev/null; then
    echo "already applied $(basename "$p")"
  else
    echo "WARNING: $(basename "$p") does not apply"; exit 1
  fi
done

echo "paras-thirdparty src/ ready:"
for d in embeddedsw FreeRTOS-Plus-TCP mbedtls; do
  printf '  %-18s %s\n' "$d" "$(git -C $d describe --tags --always 2>/dev/null || echo '(no git data)')"
done
