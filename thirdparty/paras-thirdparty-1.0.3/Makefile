# SPDX-License-Identifier: LicenseRef-PARAS
# paras-thirdparty: the third-party code PARAS builds use, kept out of the
# PARAS tree (THIRD_PARTY_NOTICES.md), and its own build. An application TOP
# names this folder in configure/RELEASE (PARAS_THIRDPARTY) and runs these
# targets for its board targets; PARAS base is then built against the
# platform (ZYNQMP_PLATFORM=zynqmp/build-<board>).
#
#   make fetch                 download embeddedsw, FreeRTOS+TCP, Mbed TLS into src/
#                              and apply zynqmp/patches
#   make platform BOARD=<b>    FreeRTOS + FreeRTOS+TCP + Xilinx BSP for a board
#                              (BZ10V2, ZCU216, QEMU, any case) -> zynqmp/build-<b>/
#                              with paras-platform.mk; needs aarch64-none-elf-gcc, cmake
#   make bootbin BOARD=<b> APP=<elf> OUT=<BOOT.BIN> [BIT=<.bit|none>] [FSBL=<elf>] [PMUFW=<elf|none>]
#                              SD-card image: FSBL + bitstream (zynqmp/vendor/<b>, or BIT=) + APP
#   make run-qemu APP=<elf>    run an image for qemu-zcu102 in QEMU (zynqmp/scripts/run-qemu.sh)
#   make bootgen               build the open-source bootgen (src/bootgen) for BOOT.BIN
#   make notices OUT=<dir>     the licence notices to give with a PARAS image:
#                              THIRD_PARTY_NOTICES.md, licenses/, newlib's licence
#                              files from the toolchain (CC=aarch64-none-elf-gcc)
#   make check                 licence lines and notices complete (needs the PARAS
#                              tree: PARAS=../PARAS)
#   make status                what is downloaded and built
TOP := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
BOARD ?= qemu-zcu102
# Any case, as PARAS and the TOPs take it: BZ10V2, ZCU216, QEMU (= qemu-zcu102).
override BOARD := $(shell echo '$(strip $(BOARD))' | tr A-Z_ a-z-)
override BOARD := $(if $(filter qemu,$(BOARD)),qemu-zcu102,$(BOARD))
# zynqmp/build-<board> (QEMU: build-qemu)
PLATFORM_DIR = $(TOP)/zynqmp/build-$(if $(filter qemu-zcu102,$(BOARD)),qemu,$(BOARD))
PARAS ?= $(firstword $(wildcard $(TOP)/../PARAS $(TOP)/../PARAS-*))
CC ?= aarch64-none-elf-gcc
BOOTGEN_TAG ?= xilinx_v2026.2
BOOTGEN := $(TOP)/src/bootgen/build/bin/bootgen

.PHONY: all fetch platform bootbin run-qemu bootgen notices check status help
all help:
	@sed -n '2,23p' $(TOP)/Makefile | sed 's/^# \{0,1\}//'

# Built once per board; again only when asked (make platform) or missing.
platform:
	@BOARD=$(BOARD) BUILD=$(PLATFORM_DIR) $(TOP)/zynqmp/scripts/build.sh

bootbin:
	@test -n "$(APP)" -a -n "$(OUT)" || { echo "make bootbin BOARD=<board> APP=<elf> OUT=<BOOT.BIN>"; exit 1; }
	@test -d $(TOP)/zynqmp/vendor/$(BOARD) || { echo "no vendor boot files for BOARD=$(BOARD) (zynqmp/vendor/)"; exit 1; }
	@$(TOP)/zynqmp/scripts/make-bootbin.sh BOARD=$(BOARD) APP=$(abspath $(APP)) OUT=$(abspath $(OUT)) \
	    $(call bootfile,BIT) $(call bootfile,FSBL) $(call bootfile,PMUFW)

# BIT=, FSBL=, PMUFW= for another Vivado design (its Vitis export): a path,
# or none (BIT, PMUFW) to leave it out. Empty: the board's files in zynqmp/vendor/<b>.
bootfile = $(if $(filter none,$($(1))),$(1)=none,$(if $($(1)),$(1)=$(abspath $($(1)))))

run-qemu:
	@test -n "$(APP)" || { echo "make run-qemu APP=<elf> [HOST_PVA_TCP=15075 ...]"; exit 1; }
	@$(TOP)/zynqmp/scripts/run-qemu.sh $(abspath $(APP))

fetch:
	@$(TOP)/scripts/fetch.sh

# bootgen needs g++, make and the OpenSSL headers (libssl-dev or openssl-devel).
bootgen: $(BOOTGEN)
$(BOOTGEN):
	@[ -d $(TOP)/src/bootgen ] || git clone --depth 1 --branch $(BOOTGEN_TAG) \
	    https://github.com/Xilinx/bootgen.git $(TOP)/src/bootgen
	$(MAKE) -C $(TOP)/src/bootgen -j"$$(nproc)"

notices:
	@test -n "$(OUT)" || { echo "make notices OUT=<dir>"; exit 1; }
	@mkdir -p $(OUT)/licenses
	@cp $(TOP)/THIRD_PARTY_NOTICES.md $(OUT)/
	@cp $(TOP)/licenses/* $(OUT)/licenses/
	@cc=$$(command -v $(CC) 2>/dev/null); root=$${cc:+$$(cd $$(dirname $$cc)/.. && pwd)}; \
	 found=$$(test -n "$$root" && find $$root -maxdepth 6 \( -name 'COPYING.NEWLIB' -o -name 'COPYING.LIBGLOSS' \) 2>/dev/null | head -4); \
	 if [ -n "$$found" ]; then for f in $$found; do cp $$f $(OUT)/licenses/newlib-$$(basename $$f).txt; done; \
	 else echo "newlib licence files not found under the toolchain of $(CC): add COPYING.NEWLIB from the toolchain's newlib source" > $(OUT)/licenses/NEWLIB-MISSING.txt; fi
	@echo " notices -> $(OUT)"

check:
	@test -f "$(PARAS)/tools/check_licenses.py" || { echo "make check PARAS=<PARAS tree>"; exit 1; }
	@python3 $(PARAS)/tools/check_licenses.py --thirdparty $(TOP)

status:
	@for d in embeddedsw FreeRTOS-Plus-TCP mbedtls bootgen; do \
	   if [ -d $(TOP)/src/$$d ]; then printf '  %-18s %s\n' $$d "$$(git -C $(TOP)/src/$$d describe --tags --always 2>/dev/null || echo present)"; \
	   else printf '  %-18s %s\n' $$d 'not downloaded (make fetch)'; fi; done
	@for b in $(TOP)/zynqmp/build-*; do [ -f $$b/paras-platform.mk ] && echo "  platform: $$b" || true; done
	@[ -x $(BOOTGEN) ] && echo "  bootgen built: $(BOOTGEN)" || echo "  bootgen not built (make bootgen)"
