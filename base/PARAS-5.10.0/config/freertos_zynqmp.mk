# SPDX-License-Identifier: LicenseRef-PARAS
# ============================================================================
# PARAS - FreeRTOS on ZynqMP Cortex-A53 (BZ10V2, ZCU216, QEMU xlnx-zcu102)
#
# PARAS base for a board, built against a platform that paras-thirdparty
# makes (FreeRTOS, FreeRTOS+TCP, Xilinx BSP, linker script):
#
#   make -C <paras-thirdparty> platform BOARD=bz10v2           (once)
#   make OS=FREERTOS FREERTOS_PORT=ZYNQMP \
#        ZYNQMP_PLATFORM=<paras-thirdparty>/zynqmp/build-bz10v2 libs
#
# Normally an application TOP does both: its configure/RELEASE names PARAS
# and paras-thirdparty, and `make TARGET=FREERTOS_ZYNQMP_BZ10V2` there builds
# the platform, this base (lib/, include/, cfg/FREERTOS_ZYNQMP_BZ10V2.mk) and
# the App's IOC image and BOOT.BIN (docs/APPS.md "Board targets").
#
# This file also builds the core's own demo and test images (PVAServerDemo,
# CAPVAServerDemo, PARASIOCTest, the driver test) with a database packed in
# (ZYNQMP_ROOTFS_DB), for the core's tests in QEMU:
#   make OS=FREERTOS FREERTOS_PORT=ZYNQMP ZYNQMP_PLATFORM=... \
#        PARAS_CONFIG=config/ca_pva.config ZYNQMP_ROOTFS_DB=tests/db/paras_all_records.db
#
# Same OSAL, same component selection as the FreeRTOS POSIX simulator; only
# what sits under the OSAL changes:
#
#   POSIX simulator                 ZynqMP
#   -----------------------------   -------------------------------------------
#   FreeRTOS POSIX port             Xilinx FreeRTOS Cortex-A53 port (EL3, GIC)
#   FreeRTOS+TCP + libslirp         FreeRTOS+TCP + GEM (xilinx_ultrascale)
#   FreeRTOSNetworkSupport.c        the platform's port/paras_net.c (same API)
#   host gcc, host file system      aarch64-none-elf-gcc, files in a ROM archive
#
# The platform's paras-platform.mk (included by the Makefile) gives the
# compiler, flags, include paths, libraries, linker script, and where
# paras-thirdparty is (ZYNQMP_THIRDPARTY: vendor boot files, Mbed TLS).
# PARAS's own start-up for the board is OSAL/FreeRTOS/zynqmp/ (paras_start.cpp
# owns main(); paras_fault.c, paras_entropy.c, paras_test_start.cpp).
# ============================================================================

ZYNQMP_START_DIR := OSAL/FreeRTOS/zynqmp
ZYNQMP_START_SRC := $(ZYNQMP_START_DIR)/paras_start.cpp

ifneq ($(ZYNQMP_BSP),$(ZYNQMP_BOARD))
ifeq ($(filter help help-% clean clean-libs distclean dist check-licenses test-licenses,$(MAKECMDGOALS)),)
    $(error ZYNQMP_BSP=$(ZYNQMP_BSP), but the platform $(ZYNQMP_PLATFORM) is for $(ZYNQMP_BOARD))
endif
endif

# make ... zynqmp-bootbin: SD-card image $(BUILD_DIR)/BOOT.BIN of a core demo
#   = FSBL + bitstream (paras-thirdparty zynqmp/vendor/<board>) + the IOC. The
#   default is the demo IOC with the UART shell for the selected protocols:
#   CAPVAServerDemo (PVA+CA), PVAServerDemo (PVA) or CAServerDemo (CA).
#   PARASIOCTest has no shell. Pick another program with ZYNQMP_BOOT_APP=<elf>.
#   Your own IOC's BOOT.BIN is made in its App TOP.
# Driver bring-up program instead of the IOC (docs/HAL.md section 7):
#   ZYNQMP_TEST_SRC=my_test.cpp   its main() runs as the task "drvtest"
#   ZYNQMP_TEST_PRIORITY=25       FreeRTOS priority of that task (1..31)
#   ZYNQMP_TEST_ARGS=/paras/board.hal   argv[1] (ZYNQMP_ROOTFS_BOARD puts the file there)
# make ... ZYNQMP_TEST_SRC=... zynqmp-test       the ELF only: $(BUILD_DIR)/drvtest
# make ... ZYNQMP_TEST_SRC=... zynqmp-bootbin    BOOT.BIN with it
ZYNQMP_TEST_SRC      ?=
ZYNQMP_TEST_PRIORITY ?= 25
ZYNQMP_TEST_ARGS     ?= /paras/board.hal
ifneq ($(ZYNQMP_TEST_SRC),)
ZYNQMP_BOOT_APP ?= $(BUILD_DIR)/drvtest
endif
ZYNQMP_BOOT_APP ?= $(BUILD_DIR)/$(if $(call paras_on,PARAS_PROTO_PVA),$(if $(call paras_on,PARAS_PROTO_CA),CAPVAServerDemo,PVAServerDemo),CAServerDemo)
.PHONY: zynqmp-bootbin
zynqmp-bootbin: $(ZYNQMP_BOOT_APP) zynqmp-notices
	@$(MAKE) --no-print-directory -C $(ZYNQMP_THIRDPARTY) bootbin BOARD=$(ZYNQMP_BOARD) \
	    APP=$(abspath $(ZYNQMP_BOOT_APP)) OUT=$(abspath $(BUILD_DIR)/BOOT.BIN)
	@echo "Notices for the image: $(ZYNQMP_NOTICES)/ (give it with BOOT.BIN)"
	@test ! -f $(ZYNQMP_NOTICES)/licenses/NEWLIB-MISSING.txt || cat $(ZYNQMP_NOTICES)/licenses/NEWLIB-MISSING.txt

# Licence notices for whoever gets the image: $(BUILD_DIR)/notices/ = PARAS's
# LICENSE and COPYRIGHT, and paras-thirdparty's notices and licence texts with
# the toolchain's newlib licence files (its `make notices`).
ZYNQMP_NOTICES := $(BUILD_DIR)/notices
.PHONY: zynqmp-notices
zynqmp-notices:
	@rm -rf $(ZYNQMP_NOTICES) && mkdir -p $(ZYNQMP_NOTICES)
	@cp LICENSE COPYRIGHT $(ZYNQMP_NOTICES)/
	@$(MAKE) --no-print-directory -C $(ZYNQMP_THIRDPARTY) notices OUT=$(abspath $(ZYNQMP_NOTICES)) CC=$(CC) >/dev/null

ZYNQMP_ROOTFS_DB    ?= Demo/db/paras_ioc_test.db
# Macros substituted into the database when it is put in the image
# ("P=BZ10:DMA:,DRV=dma0": $(P) and ${P} replaced), and an optional board
# file (docs/HAL.md), installed as /paras/board.hal, which DTYP "Driver"
# loads at start. The AXI DMA loopback on the BZ10V2:
#   make OS=FREERTOS FREERTOS_PORT=ZYNQMP \
#        ZYNQMP_ROOTFS_DB=examples/hal/bz10v2-axidma/db/axidma.db \
#        ZYNQMP_ROOTFS_MACROS="P=BZ10:DMA:,DRV=dma0" \
#        ZYNQMP_ROOTFS_BOARD=examples/hal/bz10v2-axidma/board.hal
comma := ,
ZYNQMP_ROOTFS_MACROS ?=
ZYNQMP_ROOTFS_BOARD ?=
ZYNQMP_APP_DEFINES  ?=

# Stack of every PARAS task, in KB (default and minimum: tasks that ask for
# less get this). Stacks come from the 512 MB heap; 30 tasks at 128 KB = 4 MB.
# Check the result with the shell's `tasks` command (free stack, 8-byte words).
ZYNQMP_TASK_STACK_KB ?= 64
ifeq ($(shell test "$(ZYNQMP_TASK_STACK_KB)" -ge 16 -a "$(ZYNQMP_TASK_STACK_KB)" -le 4096 2>/dev/null && echo ok),)
$(error ZYNQMP_TASK_STACK_KB=$(ZYNQMP_TASK_STACK_KB): give a number of KB from 16 to 4096)
endif
ZYNQMP_TASK_STACK_BYTES := $(shell echo $$(( $(ZYNQMP_TASK_STACK_KB) * 1024 )))

$(call paras_info,)
$(call paras_info,========================================)
$(call paras_info,Building PARAS for FREERTOS on ZynqMP ($(ZYNQMP_BOARD)))
$(call paras_info,Platform: $(ZYNQMP_PLATFORM))
$(call paras_info,Database: $(ZYNQMP_ROOTFS_DB))
$(call paras_info,Task stack: $(ZYNQMP_TASK_STACK_KB) KB (ZYNQMP_TASK_STACK_KB))
$(call paras_info,========================================)

CC  := $(ZYNQMP_CROSS)gcc
CXX := $(ZYNQMP_CROSS)g++

# Same FreeRTOS OSAL as the POSIX simulator. FreeRTOSNetworkSupport.c (libslirp)
# is replaced by the platform's GEM bring-up, which has the same API.
OSAL_CPP_SOURCES := \
    OSAL/FreeRTOS/OSALSocketFreeRTOS.cpp \
    OSAL/FreeRTOS/OSALTaskFreeRTOS.cpp \
    OSAL/FreeRTOS/OSALMutexFreeRTOS.cpp \
    OSAL/FreeRTOS/OSALTimerEventFreeRTOS.cpp \
    OSAL/FreeRTOS/OSALEventFreeRTOS.cpp \
    OSAL/FreeRTOS/OSALTimeFreeRTOS.cpp \
    OSAL/FreeRTOS/OSALDiagFreeRTOS.cpp

OSAL_C_SOURCES :=

OS_INCLUDES := \
    -IOSAL/FreeRTOS \
    $(ZYNQMP_INCLUDES)

OS_DEFINES := \
    -DOSAL_TARGET_OS=OSAL_OS_FREERTOS \
    -DPARAS_OS_FREERTOS \
    -DPARAS_STARTUP_ROMFS \
    -DPARAS_FREERTOS_A53_COUNTER \
    -DPARAS_TASK_STACK_MIN_BYTES=$(ZYNQMP_TASK_STACK_BYTES)u \
    -DPVA_OSAL_FREERTOS_TASK_STACK=$(shell echo $$(( $(ZYNQMP_TASK_STACK_BYTES) / 8 )))u \
    -DPARAS_MONITOR_SENDER_STACK_BYTES=$(ZYNQMP_TASK_STACK_BYTES)u \
    -DPARAS_CA_TASK_STACK_BYTES=$(ZYNQMP_TASK_STACK_BYTES)u \
    $(ZYNQMP_DEFINES) \
    $(ZYNQMP_APP_DEFINES)

OS_CFLAGS := \
    $(ZYNQMP_CPU_FLAGS) \
    -ffunction-sections -fdata-sections \
    -Wno-unused-parameter

OS_CXXFLAGS := \
    $(ZYNQMP_CPU_FLAGS) \
    -ffunction-sections -fdata-sections

OS_LDFLAGS := \
    $(ZYNQMP_CPU_FLAGS) \
    -T$(ZYNQMP_LDSCRIPT) \
    -Wl,--gc-sections \
    -Wl,-Map=$(BUILD_DIR)/paras.map

# Platform libraries first; one group so the BSP syscalls resolve newlib.
# -u __malloc_lock/__malloc_unlock: take the thread-safe versions from the
# platform (port/newlib_lock_freertos.c). Without it, libc's own no-op
# versions win: newlib's malloc pulls mlock.o from libc in the same archive
# pass, before the platform library is searched again - and C++ new/delete
# from many tasks then corrupt the heap (crash in _free_r under load).
ZYNQMP_FORCE_SYMBOLS := -Wl,-u,__malloc_lock -Wl,-u,__malloc_unlock
OS_LDLIBS := \
    $(ZYNQMP_FORCE_SYMBOLS) \
    -Wl,--start-group $(ZYNQMP_LIBS) -lstdc++ -lm -lc -lgcc -Wl,--end-group

# ---------------------------------------------------------------------------
# Start-up and ROM file system (linked into every target)
# ---------------------------------------------------------------------------
ZYNQMP_DIR         := $(BUILD_DIR)/zynqmp
ZYNQMP_ROOTFS_TAR  := $(ZYNQMP_DIR)/rootfs.tar
ZYNQMP_ROOTFS_C    := $(ZYNQMP_DIR)/rootfs_tar.c
ZYNQMP_OBJECTS     := \
    $(ZYNQMP_DIR)/paras_start.o \
    $(ZYNQMP_DIR)/paras_fault.o \
    $(ZYNQMP_DIR)/rootfs_tar.o

# ---------------------------------------------------------------------------
# Secure PVA (PARAS_PROTO_SPVA=y, Mbed TLS; docs/SPVA.md "Boards")
#
#   ZYNQMP_ROOTFS_ID=<folder>   key.pem, cert.pem, ca.pem: this IOC's TLS
#                               identity, put in the image as /paras/id/
#   ZYNQMP_ROOTFS_ID=<file.pem> key + certificate + CA certificates in one
#                               file, put in the image as /paras/id.pem
#   The key must not be encrypted (no password file on the board). The image
#   then holds the private key: whoever reads BOOT.BIN (SD card, QSPI) has it.
#   paras_start.cpp sets EPICS_PVAS_TLS_KEYCHAIN to it when present.
#
#   ZYNQMP_ENTROPY   where TLS gets its random numbers (port/paras_entropy.c)
#     jitter-test    CPU timing jitter: QEMU and bring-up only (default on
#                    qemu-zcu102; prints a warning)
#     trng           TRNG core in the PL, ZYNQMP_TRNG_BASE=<AXI address>; its
#                    register layout (defaults: data +0x4, ready bit 0 of +0x0):
#                      ZYNQMP_TRNG_DATA=<offset>      data register
#                      ZYNQMP_TRNG_READY=<offset>|none  bit 0 = new word ready
#                      ZYNQMP_TRNG_ENABLE=<offset>:<value>  written once first
#                      ZYNQMP_TRNG_GAP_US=<us>        minimum time between reads
#                    e.g. data at +0, enable at +4, no ready flag:
#                      ZYNQMP_TRNG_DATA=0x0 ZYNQMP_TRNG_READY=none
#                      ZYNQMP_TRNG_ENABLE=0x4:0x1 ZYNQMP_TRNG_GAP_US=10
#                    entropyShow (IOC shell) measures the raw words.
#     adc            RF-ADC noise, board code provides paras_adc_noise_word()
#     none           no source: TLS does not start (default on boards until
#                    one is chosen)
# ---------------------------------------------------------------------------
#   ZYNQMP_ROOTFS_ENV=<file>    NAME=VALUE lines (# comments), put in the image as
#                               /paras/env and set by paras_start.cpp before the
#                               IOC starts, e.g. EPICS_PVAS_TLS_PORT=15077 or
#                               EPICS_PVAS_TLS_OPTIONS=client_cert=optional
#   ZYNQMP_CRYPTO_EXT=y   Mbed TLS built with the A53's Arm v8 cryptography
#                         extension (AES, GCM, SHA-256 instructions):
#                         AES-GCM ~40x faster than plain C (Xilinx WP512);
#                         the CSU AES engine is not used (docs/SPVA.md).
#                         n: plain C (a core without the extension).
ZYNQMP_ROOTFS_ID ?=
ZYNQMP_ROOTFS_ENV ?=
ZYNQMP_CRYPTO_EXT ?= y
ifeq ($(ZYNQMP_CRYPTO_EXT)$(call paras_on,PARAS_PROTO_SPVA),yy)
MBEDTLS_CPU_CFLAGS := $(filter-out -mcpu=% -march=%,$(OS_CFLAGS)) -mcpu=cortex-a53+crypto
SPVA_DEFINES += -DPARAS_MBEDTLS_ARMV8_CRYPTO
endif
ZYNQMP_ENTROPY   ?= $(if $(filter qemu-zcu102,$(ZYNQMP_BSP)),jitter-test,none)
ZYNQMP_TRNG_BASE ?=
ZYNQMP_TRNG_DATA   ?=
ZYNQMP_TRNG_READY  ?=
ZYNQMP_TRNG_ENABLE ?=
ZYNQMP_TRNG_GAP_US ?=
ZYNQMP_TRNG_DEFINES = -DPARAS_TRNG_BASE=$(ZYNQMP_TRNG_BASE) \
    $(if $(ZYNQMP_TRNG_DATA),-DPARAS_TRNG_DATA=$(ZYNQMP_TRNG_DATA)) \
    $(if $(filter none,$(ZYNQMP_TRNG_READY)),-DPARAS_TRNG_NO_READY,$(if $(ZYNQMP_TRNG_READY),-DPARAS_TRNG_READY=$(ZYNQMP_TRNG_READY))) \
    $(if $(ZYNQMP_TRNG_ENABLE),-DPARAS_TRNG_ENABLE_OFFSET=$(word 1,$(subst :, ,$(ZYNQMP_TRNG_ENABLE))) -DPARAS_TRNG_ENABLE_VALUE=$(word 2,$(subst :, ,$(ZYNQMP_TRNG_ENABLE)))) \
    $(if $(ZYNQMP_TRNG_GAP_US),-DPARAS_TRNG_GAP_US=$(ZYNQMP_TRNG_GAP_US))
ifneq ($(ZYNQMP_TRNG_ENABLE),)
ifneq ($(words $(subst :, ,$(ZYNQMP_TRNG_ENABLE))),2)
    $(error ZYNQMP_TRNG_ENABLE=$(ZYNQMP_TRNG_ENABLE): use <offset>:<value>, e.g. 0x4:0x1)
endif
endif
ZYNQMP_ENTROPY_DEFINE := $(strip \
    $(if $(filter jitter-test,$(ZYNQMP_ENTROPY)),-DPARAS_ENTROPY_SOURCE_JITTER) \
    $(if $(filter trng,$(ZYNQMP_ENTROPY)),-DPARAS_ENTROPY_SOURCE_TRNG $(ZYNQMP_TRNG_DEFINES)) \
    $(if $(filter adc,$(ZYNQMP_ENTROPY)),-DPARAS_ENTROPY_SOURCE_ADC))
ifeq ($(filter jitter-test trng adc none,$(ZYNQMP_ENTROPY)),)
    $(error ZYNQMP_ENTROPY=$(ZYNQMP_ENTROPY): use jitter-test, trng, adc or none)
endif
ifeq ($(ZYNQMP_ENTROPY)$(ZYNQMP_TRNG_BASE),trng)
    $(error ZYNQMP_ENTROPY=trng needs ZYNQMP_TRNG_BASE=<AXI address of the TRNG core>)
endif
ifeq ($(call paras_on,PARAS_PROTO_SPVA),y)
ifneq ($(ZYNQMP_ENTROPY),none)
ZYNQMP_OBJECTS += $(ZYNQMP_DIR)/paras_entropy.o
endif
$(call paras_info,SPVA: Mbed TLS $(MBEDTLS_DIR) - crypto extension $(ZYNQMP_CRYPTO_EXT) - entropy $(ZYNQMP_ENTROPY) - identity $(or $(ZYNQMP_ROOTFS_ID),none: TLS off))
endif

# Rebuild when the entropy choice changes (no source file is newer then).
ZYNQMP_ENTROPY_INPUTS := $(ZYNQMP_DIR)/entropy.inputs
$(call paras_inputs,$(ZYNQMP_ENTROPY_INPUTS),$(ZYNQMP_ENTROPY) $(ZYNQMP_ENTROPY_DEFINE))
$(ZYNQMP_DIR)/paras_entropy.o: $(ZYNQMP_START_DIR)/paras_entropy.c $(ZYNQMP_ENTROPY_INPUTS)
	@mkdir -p $(dir $@)
	@echo " CC $<"
	$(CC) $(CFLAGS) $(OS_DEFINES) $(OS_INCLUDES) $(ZYNQMP_ENTROPY_DEFINE) -c $< -o $@

# The demo mains keep their FreeRTOS start-up code unchanged; PARAS's
# paras_start.cpp owns main() and calls them with the database/DBD paths.
$(BUILD_DIR)/Demo/%/main.o: CPPFLAGS += -Dmain=paras_app_main

# Fault report (data abort, SError ...) instead of a silent halt. Built with
# the application, so an existing platform build keeps working.
$(ZYNQMP_DIR)/paras_fault.o: $(ZYNQMP_START_DIR)/paras_fault.c
	@mkdir -p $(dir $@)
	@echo " CC $<"
	$(CC) $(CFLAGS) $(OS_DEFINES) $(OS_INCLUDES) -c $< -o $@

$(ZYNQMP_DIR)/paras_start.o: $(ZYNQMP_START_SRC) | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	@echo " CXX $<"
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

# ---------------------------------------------------------------------------
# For application TOPs (configure/RULES_APP, board targets): `make ... libs`
# also makes lib/<target>/libparas-start.a, the start-up of an App's IOC
# (paras_start.cpp with PARAS_START_APP_IOC: network, then the App's main()
# with /paras/st.cmd in a task), and cfg/<target>.mk tells the App the
# cross compiler, the platform libraries and where paras-thirdparty is.
# ---------------------------------------------------------------------------
ZYNQMP_APP_START_OBJECTS := $(ZYNQMP_DIR)/paras_start_app.o $(ZYNQMP_DIR)/paras_fault.o
$(ZYNQMP_DIR)/paras_start_app.o: $(ZYNQMP_START_SRC) | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	@echo " CXX $< (App IOC start-up)"
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -DPARAS_START_APP_IOC -c $< -o $@
PARAS_EXTRA_LIBS += $(PARAS_LIB_DIR)/libparas-start.a
$(PARAS_LIB_DIR)/libparas-start.a: $(ZYNQMP_APP_START_OBJECTS)
	@mkdir -p $(dir $@)
	@rm -f $@
	$(AR) rcs $@ $^

# Lines added to cfg/<target>.mk (shell commands inside the Makefile's cfg recipe).
# The file must stay usable when PARAS is installed elsewhere (make install-base):
# paths inside PARAS are written as $(PARAS)/..., and the platform's compiler,
# include paths, libraries and linker script are read when the App builds, from
# paras-platform.mk in paras-thirdparty: the TOP's PARAS_THIRDPARTY (configure/
# RELEASE) + zynqmp/<build dir>, else the platform base was built with.
PARAS_CFG_EXTRA = \
    echo 'PARAS_CORE_IMAGE := zynqmp'; \
    echo 'PARAS_CORE_ZYNQMP_BOARD := $(ZYNQMP_BOARD)'; \
    echo 'PARAS_CORE_ZYNQMP_PLATFORM ?= $$(if $$(PARAS_THIRDPARTY),$$(PARAS_THIRDPARTY)/zynqmp/$(notdir $(abspath $(ZYNQMP_PLATFORM))),$(abspath $(ZYNQMP_PLATFORM)))'; \
    echo 'PARAS_CORE_ZYNQMP_THIRDPARTY := $$(if $$(PARAS_THIRDPARTY),$$(PARAS_THIRDPARTY),$(ZYNQMP_THIRDPARTY))'; \
    echo '-include $$(PARAS_CORE_ZYNQMP_PLATFORM)/paras-platform.mk'; \
    echo 'PARAS_CORE_CC := $$(ZYNQMP_CROSS)gcc'; \
    echo 'PARAS_CORE_CXX := $$(ZYNQMP_CROSS)g++'; \
    echo 'PARAS_CORE_AR := $$(ZYNQMP_CROSS)ar'; \
    echo 'PARAS_CORE_CPU_FLAGS := $$(ZYNQMP_CPU_FLAGS)'; \
    echo 'PARAS_CORE_PLATFORM_INCLUDES := $$(ZYNQMP_DEFINES) $$(ZYNQMP_INCLUDES)'; \
    echo 'PARAS_CORE_APP_CPPFLAGS := -Dmain=paras_app_main'; \
    echo 'PARAS_CORE_IMAGE_LDFLAGS := $$(ZYNQMP_CPU_FLAGS) -T$$(ZYNQMP_LDSCRIPT) -Wl,--gc-sections'; \
    echo 'PARAS_CORE_IMAGE_LIBS := $$(PARAS)/lib/$(PARAS_TARGET)/libparas-start.a $$(ZYNQMP_LIBS)'; \
    echo 'PARAS_CORE_IMAGE_SYSLIBS := $(ZYNQMP_FORCE_SYMBOLS) -lstdc++ -lm -lc -lgcc'; \
    echo 'PARAS_CORE_ENTROPY_SRC := $$(PARAS)/$(ZYNQMP_START_DIR)/paras_entropy.c'; \
    echo 'PARAS_CORE_LDFLAGS := $$(PARAS_CORE_IMAGE_LDFLAGS)'; \
    echo 'PARAS_CORE_LDLIBS := $$(PARAS_CORE_IMAGE_SYSLIBS)';

# paras/ioc.db and paras/parasSupport.dbd inside the image.
ZYNQMP_ROOTFS_ID_FILES := $(if $(ZYNQMP_ROOTFS_ID),$(if $(wildcard $(ZYNQMP_ROOTFS_ID)/key.pem),\
    $(addprefix $(ZYNQMP_ROOTFS_ID)/,key.pem cert.pem ca.pem),$(ZYNQMP_ROOTFS_ID)))
# The ROM file system is rebuilt when the files change AND when the choice of
# files changes (adding ZYNQMP_ROOTFS_ID to a build made without it, other
# macros ...): rootfs.inputs holds the settings.
ZYNQMP_ROOTFS_INPUTS := $(ZYNQMP_DIR)/rootfs.inputs
$(call paras_inputs,$(ZYNQMP_ROOTFS_INPUTS),db=$(abspath $(ZYNQMP_ROOTFS_DB)) macros=$(ZYNQMP_ROOTFS_MACROS) board=$(abspath $(ZYNQMP_ROOTFS_BOARD)) id=$(abspath $(ZYNQMP_ROOTFS_ID)) env=$(abspath $(ZYNQMP_ROOTFS_ENV)))
$(ZYNQMP_ROOTFS_TAR): $(ZYNQMP_ROOTFS_DB) $(PARAS_GENERATED_DBD) $(ZYNQMP_ROOTFS_BOARD) $(ZYNQMP_ROOTFS_ID_FILES) $(ZYNQMP_ROOTFS_ENV) $(ZYNQMP_ROOTFS_INPUTS)
	@echo " TAR $@"
	@rm -rf $(ZYNQMP_DIR)/stage
	@mkdir -p $(ZYNQMP_DIR)/stage/paras
	@cp $(ZYNQMP_ROOTFS_DB) $(ZYNQMP_DIR)/stage/paras/ioc.db
	@for m in $(subst $(comma), ,$(ZYNQMP_ROOTFS_MACROS)); do \
	   n=$${m%%=*}; v=$${m#*=}; \
	   sed -i -e "s|\$$($$n)|$$v|g" -e "s|\$${$$n}|$$v|g" $(ZYNQMP_DIR)/stage/paras/ioc.db; done
	@$(if $(ZYNQMP_ROOTFS_BOARD),cp $(ZYNQMP_ROOTFS_BOARD) $(ZYNQMP_DIR)/stage/paras/board.hal,true)
	@cp $(PARAS_GENERATED_DBD) $(ZYNQMP_DIR)/stage/paras/parasSupport.dbd
	@$(if $(ZYNQMP_ROOTFS_ENV),cp $(ZYNQMP_ROOTFS_ENV) $(ZYNQMP_DIR)/stage/paras/env,true)
	@$(if $(ZYNQMP_ROOTFS_ID),\
	  if [ -d "$(ZYNQMP_ROOTFS_ID)" ]; then \
	    mkdir -p $(ZYNQMP_DIR)/stage/paras/id && \
	    cp $(ZYNQMP_ROOTFS_ID)/key.pem $(ZYNQMP_ROOTFS_ID)/cert.pem $(ZYNQMP_ROOTFS_ID)/ca.pem $(ZYNQMP_DIR)/stage/paras/id/; \
	  else cp $(ZYNQMP_ROOTFS_ID) $(ZYNQMP_DIR)/stage/paras/id.pem; fi && \
	  if grep -q 'ENCRYPTED' $(ZYNQMP_DIR)/stage/paras/id*/key.pem $(ZYNQMP_DIR)/stage/paras/id.pem 2>/dev/null; then \
	    echo "ZYNQMP_ROOTFS_ID: the key is encrypted; the board has no password file (openssl pkey -in key.pem -out key.pem)"; exit 1; fi,true)
	@tar --format=ustar --owner=0 --group=0 -cf $@ -C $(ZYNQMP_DIR)/stage paras

$(ZYNQMP_ROOTFS_C): $(ZYNQMP_ROOTFS_TAR)
	@echo " GEN $@"
	@{ \
	  echo '/* Generated from $(ZYNQMP_ROOTFS_TAR). Do not edit. */'; \
	  echo 'const unsigned char paras_rootfs_tar[] = {'; \
	  od -An -v -tx1 $< | sed -e 's/\([0-9a-f][0-9a-f]\)/0x\1,/g'; \
	  echo '};'; \
	  echo 'const unsigned long paras_rootfs_tar_size = sizeof(paras_rootfs_tar);'; \
	} > $@

$(ZYNQMP_DIR)/rootfs_tar.o: $(ZYNQMP_ROOTFS_C)
	@echo " CC  $<"
	$(CC) $(ZYNQMP_CPU_FLAGS) -c $< -o $@
