#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-PARAS
# -----------------------------------------------------------------------------
# Run a PARAS FreeRTOS image on QEMU xlnx-zcu102 (ZynqMP Cortex-A53, EL3)
#
#   scripts/run-qemu.sh build-qemu/smoke_test.elf          # echo port only
#   EPICS=1 scripts/run-qemu.sh ~/PARAS/build/FREERTOS_ZYNQMP/PVAServerDemo  # + PVA/CA ports
#   Quit: Ctrl-A then X
#
#   secure=on  -> CPU starts at EL3, which the Xilinx FreeRTOS port expects
#   -smp 1     -> only APU core 0 exists (the BSP does not park other cores)
#   -accel tcg,thread=single (QEMU_ACCEL) -> one emulation thread. The machine
#                 still creates all its cores (4 A53 + R5); multi-threaded TCG
#                 on a multi-core host then aborts with "tcg_register_thread:
#                 assertion failed: (n < tcg_max_ctxs)". With -smp 1 a single
#                 thread costs nothing.
#   QEMU_EXTRA="..."  more QEMU options (word-split), e.g. QEMU_EXTRA="-d guest_errors"
#
# Network: QEMU user mode (slirp) on QEMU_NET (default 10.0.3.0/24):
# guest 10.0.3.15, host seen as 10.0.3.2. Not QEMU's default 10.0.2.0/24,
# because a VirtualBox VM is itself 10.0.2.15 on VirtualBox NAT; with both
# on 10.0.2.x the guest sees searches "from itself" and drops them.
# The platform's PARAS_NET_IP/GW defaults match (10.0.3.15 / 10.0.3.2).
# Always forwarded:  host 7007/tcp -> guest 7   (smoke test: nc localhost 7007)
#
# EPICS=1 also forwards PVA/CA. Host ports are configurable, because a local
# IOC / pvAccess server / caRepeater may already hold 5064-5076:
#   HOST_PVA_TCP (5075) HOST_PVA_UDP (5076) HOST_CA_TCP (5064) HOST_CA_UDP (5064)
#   HOST_SPVA_TCP (5076) -> GUEST_SPVA_TCP (5076): Secure PVA (TLS). A search
#   reply names the guest's TLS port, and the client connects to that port
#   on 127.0.0.1, so host and guest port must be the same number: to move it
#   off a port used on the host (PVACMS, a gateway), build the image with
#   EPICS_PVAS_TLS_PORT=<n> in ZYNQMP_ROOTFS_ENV and run with
#   HOST_SPVA_TCP=<n> GUEST_SPVA_TCP=<n> (docs/SPVA.md "Boards").
# A port that is already in use makes QEMU fail with
#   "Could not set up host forwarding rule ..."   -> pick another host port.
#
# PCAP=/tmp/qemu.pcap records every Ethernet frame on the guest link
# (open with: tcpdump -nn -e -r /tmp/qemu.pcap   or Wireshark).
#
# GEM selection: QEMU builds use GEM0 (default), which gets QEMU's only
# network back-end reliably. Placing the back-end on GEM1..3 with placeholder
# NICs depends on QEMU's NIC ordering and did not work with QEMU 9.x, so
# GEM_INDEX>0 is kept only for experiments. The GEM index in QEMU has no
# bearing on the board build (bsp/bz10v2 uses the board's real GEM, e.g. 3).
# "nic cadence_gem.N has no peer" warnings for the unused GEMs are harmless.
# -----------------------------------------------------------------------------
set -euo pipefail

ELF=${1:?usage: $0 <image.elf>}
QEMU=${QEMU:-qemu-system-aarch64}
GEM_INDEX=${GEM_INDEX:-0}
EPICS=${EPICS:-0}
PCAP=${PCAP:-}
QEMU_NET=${QEMU_NET:-10.0.3.0/24}
QEMU_ACCEL=${QEMU_ACCEL:-tcg,thread=single}
read -r -a EXTRA <<< "${QEMU_EXTRA:-}"

HOST_ECHO=${HOST_ECHO:-7007}
HOST_PVA_TCP=${HOST_PVA_TCP:-5075}
HOST_PVA_UDP=${HOST_PVA_UDP:-5076}
HOST_CA_TCP=${HOST_CA_TCP:-5064}
HOST_CA_UDP=${HOST_CA_UDP:-5064}
HOST_SPVA_TCP=${HOST_SPVA_TCP:-5076}
GUEST_SPVA_TCP=${GUEST_SPVA_TCP:-5076}

NICS=()
for ((i = 0; i < GEM_INDEX; i++)); do NICS+=(-net nic); done

FWD="hostfwd=tcp::${HOST_ECHO}-:7"
if [ "$EPICS" = "1" ]; then
  FWD+=",hostfwd=tcp::${HOST_PVA_TCP}-:5075,hostfwd=udp::${HOST_PVA_UDP}-:5076"
  FWD+=",hostfwd=tcp::${HOST_CA_TCP}-:5064,hostfwd=udp::${HOST_CA_UDP}-:5064"
  FWD+=",hostfwd=tcp::${HOST_SPVA_TCP}-:${GUEST_SPVA_TCP}"
  echo "EPICS forwards: PVA tcp ${HOST_PVA_TCP} udp ${HOST_PVA_UDP}, SPVA tcp ${HOST_SPVA_TCP}, CA tcp ${HOST_CA_TCP} udp ${HOST_CA_UDP}"
fi

DUMP=()
[ -n "$PCAP" ] && DUMP=(-object "filter-dump,id=dump0,netdev=n0,file=$PCAP") && echo "Capturing to $PCAP"

exec "$QEMU" \
  -M xlnx-zcu102,secure=on -smp 1 -m 2G -accel "$QEMU_ACCEL" \
  -nographic -serial mon:stdio \
  -device loader,file="$ELF",cpu-num=0 \
  "${NICS[@]}" \
  -net nic,netdev=n0 \
  -netdev user,id=n0,net="$QEMU_NET","$FWD" \
  "${DUMP[@]}" "${EXTRA[@]}"
