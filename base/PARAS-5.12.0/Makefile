# SPDX-License-Identifier: LicenseRef-PARAS
# ============================================================================
# PARAS
# Particle Accelerator Real-time Automation System
#
# OS-independent EPICS PVA implementation
#
# Targets:
#
#   make help
#       -> how to build and run everything (config/help.mk)
#
#   make
#       -> Linux (OS defaults to LINUX)
#
#   make OS=LINUX
#       -> Linux, both targets
#
#   make OS=FREERTOS
#       -> FreeRTOS POSIX + FreeRTOS+TCP + libslirp
#
#   make OS=FREERTOS BOARD=BZ10V2        (or BOARD=ZCU216, BOARD=QEMU)
#       -> FreeRTOS on a ZynqMP board, against the platform paras-thirdparty
#          built for it (make platform BOARD=<board>); see config/freertos_zynqmp.mk.
#          Same as before: OS=FREERTOS FREERTOS_PORT=ZYNQMP ZYNQMP_PLATFORM=...
#
#   make OS=ZEPHYR zephyr-export
#       -> source list, paras_config.h and DBD for the Zephyr application
#          (Demo/PVAServerDemo/zephyr, built with west; it runs this itself)
#
#   make OS=LINUX pvaserver
#       -> Build PVAServerDemo only
#
#   make OS=LINUX parasioc
#       -> Build PARASIOCTest only
#
#   make clean
#   make rebuild OS=LINUX
#
#   Component selection (record/device support, scanner, shell):
#   make OS=LINUX PARAS_CONFIG=config/minimal.config
#   make OS=LINUX PARAS_RECORD_WAVEFORM=n PARAS_DEVICE_WAVEFORM_SOFT=n
#   make OS=LINUX showconfig | check-configs
#   See docs/BUILD_CONFIGURATION.md.
#
# ============================================================================


# ============================================================================
# COMPILERS
# ============================================================================

CC  := gcc
CXX := g++


# ============================================================================
# TARGET OS
# ============================================================================

OS ?= LINUX

SUPPORTED_OS := LINUX FREERTOS UCOS3 RTEMS ZEPHYR

ifeq ($(filter $(OS),$(SUPPORTED_OS)),)
    $(error Unsupported OS '$(OS)'. Use OS=LINUX, OS=FREERTOS, OS=UCOS3, OS=RTEMS or OS=ZEPHYR)
endif


# ============================================================================
# DIRECTORIES / TARGETS
# ============================================================================

ROOT_DIR  := .

# Boards (5.8.0): make OS=FREERTOS BOARD=<board>, the same words as
# paras-thirdparty (make platform BOARD=<board>) and the TOPs. Any case:
#   BOARD=BZ10V2   BOARD=ZCU216   BOARD=QEMU (qemu-zcu102)
# BOARD implies FREERTOS_PORT=ZYNQMP and ZYNQMP_PLATFORM=
# $(PARAS_THIRDPARTY)/zynqmp/build-<board> (PARAS_THIRDPARTY default:
# ../paras-thirdparty, else the newest ../paras-thirdparty-<version>).
# The libraries still go to lib/FREERTOS_ZYNQMP[_<BOARD>] as before, and
# OS=FREERTOS FREERTOS_PORT=ZYNQMP ZYNQMP_PLATFORM=... still works.
# BOARD from the environment is ignored (Zephyr's west uses it).
ifneq ($(filter command line file override,$(origin BOARD)),)
ifneq ($(strip $(BOARD)),)
PARAS_THIRDPARTY ?= $(patsubst %/VERSION,%,$(firstword $(wildcard $(CURDIR)/../paras-thirdparty/VERSION) \
                      $(lastword $(sort $(wildcard $(CURDIR)/../paras-thirdparty-[0-9]*/VERSION))) $(CURDIR)/../paras-thirdparty/VERSION))
PARAS_BOARD := $(shell echo '$(strip $(BOARD))' | tr A-Z_ a-z-)
override PARAS_BOARD := $(if $(filter qemu,$(PARAS_BOARD)),qemu-zcu102,$(PARAS_BOARD))
ifeq ($(filter qemu-zcu102 bz10v2 zcu216 $(notdir $(wildcard $(PARAS_THIRDPARTY)/zynqmp/bsp/*)),$(PARAS_BOARD)),)
    $(error BOARD=$(BOARD): unknown board. Use BOARD=BZ10V2, BOARD=ZCU216 or BOARD=QEMU)
endif
ifneq ($(OS),FREERTOS)
    $(error BOARD=$(BOARD) is a FreeRTOS ZynqMP board: make OS=FREERTOS BOARD=$(BOARD))
endif
ifeq ($(origin FREERTOS_PORT)$(FREERTOS_PORT),command linePOSIX)
    $(error BOARD=$(BOARD) and FREERTOS_PORT=POSIX contradict: leave FREERTOS_PORT out)
endif
override FREERTOS_PORT := ZYNQMP
ZYNQMP_PLATFORM ?= $(PARAS_THIRDPARTY)/zynqmp/build-$(if $(filter qemu-zcu102,$(PARAS_BOARD)),qemu,$(PARAS_BOARD))
endif
endif

# FreeRTOS only: POSIX simulator (default) or ZYNQMP (config/freertos_zynqmp.mk)
FREERTOS_PORT ?= POSIX
ifeq ($(filter $(FREERTOS_PORT),POSIX ZYNQMP),)
    $(error Unsupported FREERTOS_PORT '$(FREERTOS_PORT)'. Use POSIX or ZYNQMP)
endif

# ZynqMP: PARAS is built against a platform (FreeRTOS, FreeRTOS+TCP, Xilinx
# BSP) made by paras-thirdparty (`make platform BOARD=<board>`), named by
# ZYNQMP_PLATFORM=<paras-thirdparty>/zynqmp/build-<board>, as RTEMS_PREFIX names
# an RTEMS installation. An application TOP passes it (configure/RELEASE).
# The board (ZYNQMP_BSP) comes from the platform.
ifeq ($(OS)$(FREERTOS_PORT),FREERTOSZYNQMP)
ifeq ($(filter help help-% clean clean-libs distclean dist check-licenses test-licenses install-base,$(MAKECMDGOALS)),)
ifeq ($(wildcard $(ZYNQMP_PLATFORM)/paras-platform.mk),)
    $(if $(PARAS_BOARD),$(error No platform for BOARD=$(BOARD) at $(ZYNQMP_PLATFORM): build it with \
      make -C $(PARAS_THIRDPARTY) platform BOARD=$(PARAS_BOARD)   (or give PARAS_THIRDPARTY=<paras-thirdparty>)))
    $(error ZYNQMP_PLATFORM=$(ZYNQMP_PLATFORM): no paras-platform.mk there. Build the platform with paras-thirdparty \
      (make -C <paras-thirdparty> platform BOARD=<qemu-zcu102|bz10v2|zcu216>) and pass ZYNQMP_PLATFORM=<paras-thirdparty>/zynqmp/build-<board>; \
      an application TOP does both (docs/THIRD_PARTY.md))
endif
include $(ZYNQMP_PLATFORM)/paras-platform.mk
ZYNQMP_BSP := $(ZYNQMP_BOARD)
ifneq ($(PARAS_BOARD),)
ifneq ($(PARAS_BOARD),$(ZYNQMP_BOARD))
    $(error BOARD=$(BOARD) but ZYNQMP_PLATFORM=$(ZYNQMP_PLATFORM) is built for $(ZYNQMP_BOARD))
endif
endif
endif
endif
ZYNQMP_BSP ?= qemu-zcu102
ZYNQMP_BSP_SUFFIX := $(if $(filter qemu-zcu102,$(ZYNQMP_BSP)),,_$(shell echo $(ZYNQMP_BSP) | tr a-z- A-Z_))
BUILD_DIR := build/$(OS)$(if $(and $(filter FREERTOS,$(OS)),$(filter ZYNQMP,$(FREERTOS_PORT))),_ZYNQMP$(ZYNQMP_BSP_SUFFIX))$(if $(and $(filter LINUX,$(OS)),$(filter mbedtls,$(PARAS_TLS_BACKEND))),_MBEDTLS)
# The target the libraries are for (lib/<target>, include/os/<target>,
# cfg/<target>.mk; an application TOP builds for it with TARGET=<target>):
# the OS, or FREERTOS_ZYNQMP[_<BOARD>] for a ZynqMP board.
PARAS_TARGET := $(if $(filter FREERTOSZYNQMP,$(OS)$(FREERTOS_PORT)),$(notdir $(BUILD_DIR)),$(OS))
PARAS_LIB_DIR := lib/$(PARAS_TARGET)

PVASERVER_TARGET := $(BUILD_DIR)/PVAServerDemo
CASERVER_TARGET  := $(BUILD_DIR)/CAServerDemo
CAPVASERVER_TARGET := $(BUILD_DIR)/CAPVAServerDemo
PARASIOC_TARGET  := $(BUILD_DIR)/PARASIOCTest

TARGETS := \
    $(PVASERVER_TARGET) \
    $(PARASIOC_TARGET)

# uC/OS-III: the IOC with PVA server and shell (PVAServerDemo). PARASIOCTest
# has no uC/OS-III start-up code.
ifeq ($(OS),UCOS3)
TARGETS := $(PVASERVER_TARGET)
endif

# RTEMS: likewise only PVAServerDemo (start-up in Demo/PVAServerDemo/rtems_init.c).
ifeq ($(OS),RTEMS)
TARGETS := $(PVASERVER_TARGET)
endif

# Zephyr: make builds nothing. The image is built by Zephyr's CMake (west
# build Demo/PVAServerDemo/zephyr), which calls `make OS=ZEPHYR zephyr-export`
# for the component selection; `make OS=ZEPHYR` (all) does the same export.
ifeq ($(OS),ZEPHYR)
TARGETS :=
endif

# Both demo applications run the PVA server. Without it (PARAS_PROTO_PVA=n)
# they are not built; the CA demo application arrives with the CA server.
# (The protocol options are read later, from config/components.mk, so this
# filter is applied with deferred expansion below.)


# ============================================================================
# PARAS COMPONENT SELECTION
#
# Record support, device support, the scanner and the IOC shell are chosen in
# config/paras.config (or PARAS_CONFIG=<file>, or NAME=y|n on the command
# line). components.mk turns the selection into PARAS_SELECTED_SOURCES, the
# generated paras_config.h, and the generated parasSupport.dbd.
# ============================================================================

# `all` must be the default goal. components.mk defines the generated
# config-header rule; without this line that rule became the default, so a
# plain `make OS=LINUX` only generated paras_config.h and built nothing,
# leaving any older executables in place.
.DEFAULT_GOAL := all

# Build banners, silent for make help (config/help.mk).
paras_info = $(if $(filter help help-%,$(MAKECMDGOALS)),,$(info $(1)))

include config/components.mk


# ============================================================================
# INITIALIZE OS VARIABLES
# ============================================================================

OSAL_CPP_SOURCES :=
OSAL_C_SOURCES   :=
OS_INCLUDES      :=
OS_DEFINES       :=
OS_LDFLAGS       :=
OS_LDLIBS        :=

FREERTOS_OBJECTS :=


# ============================================================================
# PARAS REGISTRY
# ============================================================================

PARAS_REGISTRY_CPP_SOURCES := \
    Registry/PARASRegistry.cpp \
    Registry/DeviceImplementationRegistry.cpp \
    Registry/DeviceSupportDBD.cpp


# ============================================================================
# RECORD SUPPORT REGISTRY
# ============================================================================

RECORD_SUPPORT_CPP_SOURCES := \
    RecordSupport/RecordSupportRegistry.cpp


# ============================================================================
# DEVICE SUPPORT REGISTRY
# ============================================================================

DEVICE_SUPPORT_CPP_SOURCES := \
    DeviceSupport/DeviceSupportRegistry.cpp


# ============================================================================
# COMMON PVA SOURCES
# ============================================================================

# The PVA/ directory holds two things. The record data model is used by the
# IOC core, record support and device support, so it is always built. The
# pvAccess transport is built only with PARAS_PROTO_PVA=y. No source file
# changes; PVA_CPP_SOURCES keeps its original contents and order, so a
# PVA build links exactly as before.

PVA_CPP_SOURCES := \
    PVA/PVAUDP.cpp \
    PVA/BufferReader.cpp \
    PVA/BufferWriter.cpp \
    PVA/PVABeacon.cpp \
    PVA/Serialization.cpp \
    PVA/PVASearchResponse.cpp \
    PVA/PVASearchRequest.cpp \
    PVA/PVAConnection.cpp \
    PVA/MonitorOutbox.cpp \
    PVA/PVAWire.cpp \
    PVA/PVARpc.cpp \
    PVA/NTNDArray.cpp \
    PVA/PVAIOCBridge.cpp \
    PVA/PVDatabase.cpp \
    PVA/BitSet.cpp \
    PVA/TypeDef.cpp \
    PVA/NTScalarType.cpp \
    PVA/PVValue.cpp \
    PVA/PVValueConverter.cpp \
    PVA/DBParser.cpp \
    PVA/PVRecordFactory.cpp

PVA_MODEL_CPP_SOURCES := \
    $(if $(call paras_on,PARAS_RECORD_NDARRAY),PVA/NTNDArray.cpp) \
    PVA/PVDatabase.cpp \
    PVA/TypeDef.cpp \
    PVA/NTScalarType.cpp \
    PVA/PVValue.cpp \
    PVA/PVValueConverter.cpp \
    PVA/DBParser.cpp \
    PVA/PVRecordFactory.cpp

# Secure PVA (PARAS_PROTO_SPVA, Linux): TLS for the PVA transport, OpenSSL.
# The certificate-status monitor watches CERT:STATUS PVs with the PARAS
# pvAccess client (Client/): its sources are linked in too (make's $^ drops
# the duplicates where a target also has the CA codec or the client).
SPVA_CPP_SOURCES := \
    PVA/Spva/SpvaConfig.cpp \
    PVA/Spva/X509Info.cpp \
    PVA/Spva/TlsContext.cpp \
    PVA/Spva/TlsSocket.cpp \
    PVA/Spva/CertStatus.cpp \
    PVA/Spva/CertStatusMonitor.cpp \
    Client/ParasClient.cpp \
    Client/ClientCA.cpp \
    Client/ClientPVA.cpp \
    CA/CAWire.cpp \
    CA/CADbr.cpp
# paras_inputs(file,text): keep make variables that change how a target is
# built in a small file, rewritten only when they change. A target that
# depends on the file is then rebuilt when, e.g., ZYNQMP_ROOTFS_ID or
# ZYNQMP_ENTROPY changes, even though no source file is newer.
paras_streq = $(and $(findstring x$(1)x,x$(2)x),$(findstring x$(2)x,x$(1)x))
paras_inputs = $(if $(filter help help-% clean distclean dist,$(MAKECMDGOALS)),,$(shell mkdir -p $(dir $(1)))$(if $(call paras_streq,$(strip $(file <$(1))),inputs $(strip $(2))),,$(file >$(1),inputs $(strip $(2)))))

SPVA_LDLIBS := -lssl -lcrypto
SPVA_DEFINES :=
MBEDTLS_OBJECTS :=

# Mbed TLS backend (PARAS_TLS_BACKEND=mbedtls, the default on an RTOS): the
# Mbed TLS library is compiled from MBEDTLS_DIR with PARAS's configuration
# (PVA/Spva/Tls/paras_mbedtls_config.h: TLS 1.3 server only). No OpenSSL,
# no PARAS client, no certificate status.
# The sources are third-party code, not in this tree: on ZynqMP the platform
# names them (paras-thirdparty/src/mbedtls); on Linux give MBEDTLS_DIR (an
# application TOP passes $(PARAS_THIRDPARTY)/src/mbedtls).
MBEDTLS_DIR ?= $(ZYNQMP_MBEDTLS_DIR)
MBEDTLS_CONFIG := $(CURDIR)/PVA/Spva/Tls/paras_mbedtls_config.h
ifeq ($(PARAS_TLS_BACKEND)$(call paras_on,PARAS_PROTO_SPVA),mbedtlsy)
ifeq ($(wildcard $(MBEDTLS_DIR)/include/mbedtls/ssl.h),)
    $(error Mbed TLS not found in MBEDTLS_DIR=$(MBEDTLS_DIR): set MBEDTLS_DIR=<paras-thirdparty>/src/mbedtls (make -C <paras-thirdparty> fetch; docs/THIRD_PARTY.md))
endif
SPVA_CPP_SOURCES := \
    PVA/Spva/SpvaConfig.cpp \
    PVA/Spva/Tls/MbedPlatform.cpp \
    PVA/Spva/Tls/MbedX509.cpp \
    PVA/Spva/Tls/TlsContextMbed.cpp \
    PVA/Spva/Tls/TlsSocketMbed.cpp
SPVA_LDLIBS :=
SPVA_DEFINES := -DPARAS_TLS_BACKEND_MBEDTLS -I$(MBEDTLS_DIR)/include \
    -DMBEDTLS_CONFIG_FILE='"$(MBEDTLS_CONFIG)"'
# PARAS_MBEDTLS_DEBUG=y: Mbed TLS's handshake trace on stderr when the
# environment has PARAS_MBEDTLS_DEBUG=<1..4> (diagnosis only; needs the
# generated library/ssl_debug_helpers_generated.c: make -C $(MBEDTLS_DIR)/library
# ssl_debug_helpers_generated.c, which wants the framework submodule).
ifeq ($(PARAS_MBEDTLS_DEBUG),y)
SPVA_DEFINES += -DPARAS_MBEDTLS_DEBUG
MBEDTLS_C_SOURCES := $(wildcard $(MBEDTLS_DIR)/library/*.c)
else
MBEDTLS_C_SOURCES := $(filter-out %/ssl_debug_helpers_generated.c,$(wildcard $(MBEDTLS_DIR)/library/*.c))
endif
MBEDTLS_OBJECTS := $(MBEDTLS_C_SOURCES:$(MBEDTLS_DIR)/library/%.c=$(BUILD_DIR)/mbedtls/%.o)
endif
ifeq ($(call paras_on,PARAS_PROTO_SPVA),y)
PVA_CPP_SOURCES += $(SPVA_CPP_SOURCES)
endif

PVA_TRANSPORT_CPP_SOURCES := \
    $(filter-out $(PVA_MODEL_CPP_SOURCES),$(PVA_CPP_SOURCES))


# ============================================================================
# CHANNEL ACCESS SERVER (PARAS_PROTO_CA)
# ============================================================================

CA_CPP_SOURCES := \
    CA/CAWire.cpp \
    CA/CADbr.cpp \
    CA/CARecordView.cpp \
    CA/CAServer.cpp \
    CA/CAShell.cpp

CASERVER_APP_CPP_SOURCES := \
    Demo/CAServerDemo/main.cpp


# ============================================================================
# COMMON OSAL
# ============================================================================

COMMON_OSAL_CPP_SOURCES := \
    OSAL/PVALogGlobals.cpp \
    OSAL/OSALWorkQueue.cpp


# ============================================================================
# COMMON REGISTRY SOURCES
# ============================================================================

COMMON_CPP_SOURCES := \
    $(PARAS_REGISTRY_CPP_SOURCES) \
    $(RECORD_SUPPORT_CPP_SOURCES) \
    $(DEVICE_SUPPORT_CPP_SOURCES)


# ============================================================================
# PVA SERVER APPLICATION
# ============================================================================

PVASERVER_APP_CPP_SOURCES := \
    Demo/PVAServerDemo/PVAServerDemo.cpp \
    Demo/PVAServerDemo/main.cpp


# ============================================================================
# PARAS IOC CORE
# ============================================================================

PARASIOC_CPP_SOURCES := \
    IOC/PARASRecordInstance.cpp \
    IOC/PARASIOC.cpp \
    IOC/IoScan.cpp \
    Core/MonitorFanout.cpp \
    IOC/PARASIOCLinks.cpp \
    IOC/DbLink.cpp \
    IOC/EpicsFieldNames.cpp \
    IOC/CalcEngine.cpp \
    IOC/PARASIOCGroups.cpp \
    IOC/Json.cpp \
    IOC/AccessSecurity.cpp \
    DeviceSupport/ConstantLink.cpp \
    Registry/PARASRegisterRecordDeviceDriver.cpp \
    $(PARAS_SELECTED_SOURCES)


# ============================================================================
# PARAS IOC TEST APPLICATION
# ============================================================================

PARASIOC_APP_CPP_SOURCES := \
    Demo/PARASIOCTest/PARASIOCDemo.cpp \
    Demo/PARASIOCTest/main.cpp



# ============================================================================
# COMMON INCLUDE PATHS
# ============================================================================

COMMON_INCLUDES := \
    -I. \
    -I./CA \
    -I./Core \
    -I$(PARAS_GENERATED_DIR) \
    -I./OSAL \
    -I./PVA \
    -I./Registry \
    -I./RecordSupport \
    -I./DeviceSupport \
    -I./IOC \
    -I./Demo/PVAServerDemo \
    -I./Demo/PARASIOCTest \
    -I./Framework \
    -I./Hal \
    -I./Driver \
    $(if $(PARAS_HAL_BACKEND),-DPARAS_HAL_BACKEND_$(shell echo $(PARAS_HAL_BACKEND) | tr a-z A-Z))


# ============================================================================
# COMMON COMPILER FLAGS
# ============================================================================

COMMON_CFLAGS := \
    -ggdb3 \
    -MMD \
    -MP

COMMON_CXXFLAGS := \
    -ggdb3 \
    -O2 \
    -std=c++11 \
    -MMD \
    -MP


# ============================================================================
# LINUX
# ============================================================================

ifeq ($(OS),LINUX)

    $(call paras_info,)
    $(call paras_info,========================================)
    $(call paras_info,Building PARAS for LINUX)
    $(call paras_info,========================================)

    OSAL_CPP_SOURCES := \
        OSAL/Linux/OSALSocketLinux.cpp \
        OSAL/Linux/OSALTaskLinux.cpp \
        OSAL/Linux/OSALMutexLinux.cpp \
        OSAL/Linux/OSALTimerEventLinux.cpp \
        OSAL/Linux/OSALEventLinux.cpp \
        OSAL/Linux/OSALTimeLinux.cpp

    OSAL_C_SOURCES :=

    OS_DEFINES := \
        -DOSAL_TARGET_OS=OSAL_OS_LINUX \
        -DPARAS_OS_LINUX

    OS_INCLUDES :=

    # Position-independent code: the same objects make the static and the
    # shared libraries in lib/LINUX (see "Libraries" below).
    OS_CFLAGS := -fPIC
    OS_CXXFLAGS := -fPIC

    OS_LDFLAGS := \
        -pthread

    OS_LDLIBS := \
        -pthread

endif


# ============================================================================
# uC/OS-III (POSIX simulator)
#
#   make OS=UCOS3 UCOS_ROOT=/path/to/uCOS-III-Simulator
#
# UCOS_ROOT is the simulator tree (uCOS-III/, uC-CPU/, uC-LIB/). Its main.c
# is not used; PARAS provides main() (Demo/PVAServerDemo/main.cpp). The
# simulator needs RTPRIO unlimited (see the simulator's README.md).
# ============================================================================

ifeq ($(OS),UCOS3)

    $(call paras_info,)
    $(call paras_info,========================================)
    $(call paras_info,Building PARAS for UCOS3 (uC/OS-III POSIX simulator))
    $(call paras_info,========================================)

    UCOS_ROOT ?= ../uCOS-III-Simulator

    ifeq ($(wildcard $(UCOS_ROOT)/uCOS-III/Source/os.h)$(filter help help-%,$(MAKECMDGOALS)),)
        $(error uC/OS-III not found: set UCOS_ROOT to the simulator tree, e.g. make OS=UCOS3 UCOS_ROOT=/path/to/uCOS-III-Simulator)
    endif

    OSAL_CPP_SOURCES := \
        OSAL/uCOS3/OSALSocketUcosSim.cpp \
        OSAL/uCOS3/OSALTaskUcos.cpp \
        OSAL/uCOS3/OSALMutexUcos.cpp \
        OSAL/uCOS3/OSALTimerEventUcos.cpp \
        OSAL/uCOS3/OSALEventUcos.cpp \
        OSAL/uCOS3/OSALTimeUcos.cpp

    OSAL_C_SOURCES :=

    # Kernel, CPU and library sources, relative to UCOS_ROOT.
    UCOS_C_SOURCES := \
        $(patsubst $(UCOS_ROOT)/%,%,$(wildcard $(UCOS_ROOT)/uCOS-III/Source/*.c)) \
        uCOS-III/Ports/POSIX/GNU/os_cpu_c.c \
        uC-CPU/cpu_core.c \
        uC-CPU/Posix/GNU/cpu_c.c \
        $(patsubst $(UCOS_ROOT)/%,%,$(wildcard $(UCOS_ROOT)/uC-LIB/*.c))

    UCOS_OBJECTS := $(UCOS_C_SOURCES:%.c=$(BUILD_DIR)/uCOS/%.o)

    OS_INCLUDES := \
        -I$(UCOS_ROOT)/uCOS-III/Source \
        -I$(UCOS_ROOT)/uCOS-III/Ports/POSIX/GNU \
        -I$(UCOS_ROOT)/uC-CPU \
        -I$(UCOS_ROOT)/uC-CPU/Posix/GNU \
        -I$(UCOS_ROOT)/uC-LIB

    OS_DEFINES := \
        -DOSAL_TARGET_OS=OSAL_OS_UCOS3 \
        -DPARAS_OS_UCOS3 \
        -D_GNU_SOURCE

    OS_CFLAGS :=
    OS_CXXFLAGS :=

    OS_LDFLAGS := \
        -pthread

    OS_LDLIBS := \
        -pthread \
        -lrt

endif


# ============================================================================
# RTEMS (Classic API OSAL, libbsd network stack)
#
#   make OS=RTEMS
#   make OS=RTEMS RTEMS_PREFIX=$HOME/rtems/7 RTEMS_BSP=zynqmp_qemu \
#        RTEMS_ROOTFS_DB=tests/db/paras_all_records.db
#
# Needs the RTEMS 7 tools, the BSP and rtems-libbsd installed in
# RTEMS_PREFIX. The database and the generated DBD are packed into a tar
# image that rtems_init.c unpacks into the in-memory file system at boot.
# Network settings: see the PARAS_RTEMS_* macros in rtems_init.c, e.g.
#   make OS=RTEMS RTEMS_APP_DEFINES='-DPARAS_RTEMS_IPADDR=\"10.0.0.5\"'
# ============================================================================

ifeq ($(OS),RTEMS)

    RTEMS_PREFIX    ?= $(HOME)/rtems/7
    RTEMS_VERSION   ?= 7
    RTEMS_ARCH      ?= aarch64
    RTEMS_BSP       ?= zynqmp_qemu
    RTEMS_ROOTFS_DB ?= tests/db/paras_all_records.db
    RTEMS_APP_DEFINES ?=

    $(call paras_info,)
    $(call paras_info,========================================)
    $(call paras_info,Building PARAS for RTEMS ($(RTEMS_ARCH)/$(RTEMS_BSP)))
    $(call paras_info,========================================)

    RTEMS_TRIPLET := $(RTEMS_ARCH)-rtems$(RTEMS_VERSION)
    RTEMS_BSP_PC  := $(RTEMS_PREFIX)/lib/pkgconfig/$(RTEMS_TRIPLET)-$(RTEMS_BSP).pc

    ifeq ($(wildcard $(RTEMS_BSP_PC))$(filter help help-%,$(MAKECMDGOALS)),)
        $(error RTEMS BSP not found: $(RTEMS_BSP_PC). Set RTEMS_PREFIX / RTEMS_ARCH / RTEMS_BSP)
    endif

    CC  := $(RTEMS_PREFIX)/bin/$(RTEMS_TRIPLET)-gcc
    CXX := $(RTEMS_PREFIX)/bin/$(RTEMS_TRIPLET)-g++

    RTEMS_BSP_CFLAGS  := $(shell pkg-config --cflags $(RTEMS_BSP_PC) 2>/dev/null)
    RTEMS_BSP_LDFLAGS := $(shell pkg-config --libs $(RTEMS_BSP_PC) 2>/dev/null)

    # Sockets: libbsd provides BSD sockets, so the Linux socket backend
    # (plain POSIX/BSD calls, no OS guard) is used unchanged.
    OSAL_CPP_SOURCES := \
        OSAL/Linux/OSALSocketLinux.cpp \
        OSAL/RTEMS/OSALTaskRtems.cpp \
        OSAL/RTEMS/OSALMutexRtems.cpp \
        OSAL/RTEMS/OSALTimerEventRtems.cpp \
        OSAL/RTEMS/OSALEventRtems.cpp \
        OSAL/RTEMS/OSALTimeRtems.cpp

    OSAL_C_SOURCES :=

    # Start-up (Init task, RTEMS and libbsd configuration) and the embedded
    # root file system.
    RTEMS_ROOTFS_DIR   := $(BUILD_DIR)/rootfs
    RTEMS_ROOTFS_TAR   := $(RTEMS_ROOTFS_DIR)/rootfs.tar
    RTEMS_ROOTFS_C     := $(RTEMS_ROOTFS_DIR)/rootfs_tar.c
    RTEMS_APP_OBJECTS  := \
        $(BUILD_DIR)/Demo/PVAServerDemo/rtems_init.o \
        $(RTEMS_ROOTFS_DIR)/rootfs_tar.o

    OS_INCLUDES := \
        -I./OSAL/RTEMS

    OS_DEFINES := \
        -DOSAL_TARGET_OS=OSAL_OS_RTEMS \
        -DPARAS_OS_RTEMS \
        $(RTEMS_APP_DEFINES)

    OS_CFLAGS   := $(RTEMS_BSP_CFLAGS)
    OS_CXXFLAGS := $(RTEMS_BSP_CFLAGS)

    OS_LDFLAGS := \
        $(RTEMS_BSP_LDFLAGS)

    OS_LDLIBS := \
        -lbsd \
        -lm

endif

# ============================================================================
# ZEPHYR (native kernel API OSAL, Zephyr BSD sockets)
#
#   west build -b native_sim Demo/PVAServerDemo/zephyr
#   west build -b native_sim Demo/PVAServerDemo/zephyr -- -DPARAS_CONFIG=config/pva.config \
#        -DPARAS_DB=tests/db/paras_all_records.db
#
# The Zephyr build compiles everything itself; make only exports the
# component selection (zephyr-export, below): the source list as a CMake
# file, the generated paras_config.h and parasSupport.dbd. See
# OSAL/Zephyr/README_ZEPHYR.md.
# ============================================================================

ifeq ($(OS),ZEPHYR)

    OSAL_CPP_SOURCES := \
        OSAL/Zephyr/OSALSocketZephyr.cpp \
        OSAL/Zephyr/OSALTaskZephyr.cpp \
        OSAL/Zephyr/OSALMutexZephyr.cpp \
        OSAL/Zephyr/OSALTimerEventZephyr.cpp \
        OSAL/Zephyr/OSALEventZephyr.cpp \
        OSAL/Zephyr/OSALTimeZephyr.cpp

    OSAL_C_SOURCES :=

    OS_INCLUDES := \
        -I./OSAL/Zephyr

    OS_DEFINES := \
        -DOSAL_TARGET_OS=OSAL_OS_ZEPHYR \
        -DPARAS_OS_ZEPHYR

endif

# ============================================================================
# FREERTOS
# ============================================================================

ifeq ($(OS),FREERTOS)
ifeq ($(FREERTOS_PORT),ZYNQMP)

    include config/freertos_zynqmp.mk

else

    $(call paras_info,)
    $(call paras_info,========================================)
    $(call paras_info,Building PARAS for FREERTOS)
    $(call paras_info,========================================)


    # ------------------------------------------------------------------------
    # FreeRTOS root
    # ------------------------------------------------------------------------

    FREERTOS_ROOT := \
        /home/radhika/Project/RTOS/FreeRTOS


    # ------------------------------------------------------------------------
    # FreeRTOS kernel
    # ------------------------------------------------------------------------

    KERNEL_DIR := \
        $(FREERTOS_ROOT)/FreeRTOS/Source


    # ------------------------------------------------------------------------
    # FreeRTOS+TCP
    # ------------------------------------------------------------------------

    FREERTOS_PLUS_TCP_DIR := \
        $(FREERTOS_ROOT)/FreeRTOS-Plus/Source/FreeRTOS-Plus-TCP/source


    # ------------------------------------------------------------------------
    # FreeRTOS configuration
    # ------------------------------------------------------------------------

    FREERTOS_CONFIG_DIR := \
        $(FREERTOS_ROOT)/FreeRTOS-Plus/Demo/FreeRTOS_Plus_TCP_Echo_Posix


    # ------------------------------------------------------------------------
    # FreeRTOS POSIX port
    # ------------------------------------------------------------------------

    FREERTOS_POSIX_DIR := \
        $(KERNEL_DIR)/portable/ThirdParty/GCC/Posix


    # ------------------------------------------------------------------------
    # libslirp
    # ------------------------------------------------------------------------

    SLIRP_CFLAGS := $(shell pkg-config --cflags slirp 2>/dev/null)
    SLIRP_LIBS   := $(shell pkg-config --libs slirp 2>/dev/null)


    # ------------------------------------------------------------------------
    # FreeRTOS OSAL
    # ------------------------------------------------------------------------

    OSAL_CPP_SOURCES := \
        OSAL/FreeRTOS/OSALSocketFreeRTOS.cpp \
        OSAL/FreeRTOS/OSALTaskFreeRTOS.cpp \
        OSAL/FreeRTOS/OSALMutexFreeRTOS.cpp \
        OSAL/FreeRTOS/OSALTimerEventFreeRTOS.cpp \
        OSAL/FreeRTOS/OSALEventFreeRTOS.cpp \
        OSAL/FreeRTOS/OSALTimeFreeRTOS.cpp \
        OSAL/FreeRTOS/OSALDiagFreeRTOS.cpp

    OSAL_C_SOURCES := \
        OSAL/FreeRTOS/FreeRTOSNetworkSupport.c


    # ------------------------------------------------------------------------
    # FreeRTOS include paths
    # ------------------------------------------------------------------------

    OS_INCLUDES := \
        -IOSAL/FreeRTOS \
        -I$(FREERTOS_CONFIG_DIR) \
        -I$(KERNEL_DIR)/include \
        -I$(KERNEL_DIR) \
        -I$(FREERTOS_POSIX_DIR) \
        -I$(FREERTOS_POSIX_DIR)/utils \
        -I$(FREERTOS_PLUS_TCP_DIR)/include \
        -I$(FREERTOS_PLUS_TCP_DIR) \
        -I$(FREERTOS_PLUS_TCP_DIR)/portable/Compiler/GCC \
        -I$(FREERTOS_PLUS_TCP_DIR)/portable/NetworkInterface/libslirp \
        $(SLIRP_CFLAGS)


    # ------------------------------------------------------------------------
    # FreeRTOS definitions
    # ------------------------------------------------------------------------

    OS_DEFINES := \
        -DOSAL_TARGET_OS=OSAL_OS_FREERTOS \
        -DPARAS_OS_FREERTOS \
        -DprojCOVERAGE_TEST=0 \
        -DHEAP3


    # ------------------------------------------------------------------------
    # FreeRTOS compiler flags
    # ------------------------------------------------------------------------

    OS_CFLAGS := \
        -Wno-unused-parameter

    OS_CXXFLAGS :=


    # ------------------------------------------------------------------------
    # FreeRTOS linker flags
    # ------------------------------------------------------------------------

    OS_LDFLAGS := \
        -pthread

    OS_LDLIBS := \
        $(SLIRP_LIBS) \
        -pthread


    # ------------------------------------------------------------------------
    # FreeRTOS kernel sources
    # ------------------------------------------------------------------------

    FREERTOS_KERNEL_SOURCES := \
        $(KERNEL_DIR)/event_groups.c \
        $(KERNEL_DIR)/list.c \
        $(KERNEL_DIR)/queue.c \
        $(KERNEL_DIR)/stream_buffer.c \
        $(KERNEL_DIR)/tasks.c \
        $(KERNEL_DIR)/timers.c


    # ------------------------------------------------------------------------
    # FreeRTOS POSIX port
    # ------------------------------------------------------------------------

    FREERTOS_POSIX_SOURCES := \
        $(FREERTOS_POSIX_DIR)/utils/wait_for_event.c \
        $(FREERTOS_POSIX_DIR)/port.c


    # ------------------------------------------------------------------------
    # FreeRTOS heap
    # ------------------------------------------------------------------------

    FREERTOS_HEAP_SOURCES := \
        $(KERNEL_DIR)/portable/MemMang/heap_3.c


    # ------------------------------------------------------------------------
    # FreeRTOS+TCP
    #
    # IMPORTANT:
    #
    # Keep this exactly as the original working configuration.
    #
    # BufferAllocation_2 is selected explicitly.
    #
    # libslirp network interface is selected explicitly.
    #
    # Do NOT add:
    #
    #   BufferAllocation_1.c
    #   portable/NetworkInterface/linux/NetworkInterface.c
    #
    # ------------------------------------------------------------------------

    FREERTOS_TCP_SOURCES := \
        $(wildcard $(FREERTOS_PLUS_TCP_DIR)/*.c) \
        $(FREERTOS_PLUS_TCP_DIR)/portable/BufferManagement/BufferAllocation_2.c \
        $(FREERTOS_PLUS_TCP_DIR)/portable/NetworkInterface/libslirp/MBuffNetifBackendLibslirp.c \
        $(FREERTOS_PLUS_TCP_DIR)/portable/NetworkInterface/libslirp/MBuffNetworkInterface.c


    # ------------------------------------------------------------------------
    # FreeRTOS object mapping
    # ------------------------------------------------------------------------

    FREERTOS_KERNEL_OBJECTS := \
        $(FREERTOS_KERNEL_SOURCES:$(KERNEL_DIR)/%.c=$(BUILD_DIR)/FreeRTOS/Kernel/%.o)

    FREERTOS_POSIX_OBJECTS := \
        $(FREERTOS_POSIX_SOURCES:$(FREERTOS_POSIX_DIR)/%.c=$(BUILD_DIR)/FreeRTOS/POSIX/%.o)

    FREERTOS_HEAP_OBJECTS := \
        $(FREERTOS_HEAP_SOURCES:$(KERNEL_DIR)/portable/MemMang/%.c=$(BUILD_DIR)/FreeRTOS/Heap/%.o)

    FREERTOS_TCP_OBJECTS := \
        $(FREERTOS_TCP_SOURCES:$(FREERTOS_PLUS_TCP_DIR)/%.c=$(BUILD_DIR)/FreeRTOS/TCP/%.o)

endif # FREERTOS_PORT
endif


# ============================================================================
# OBJECT LISTS
# ============================================================================

PVA_CPP_OBJECTS := \
    $(PVA_CPP_SOURCES:%.cpp=$(BUILD_DIR)/%.o) \
    $(MBEDTLS_OBJECTS)

PVA_MODEL_CPP_OBJECTS := \
    $(PVA_MODEL_CPP_SOURCES:%.cpp=$(BUILD_DIR)/%.o)

CA_CPP_OBJECTS := \
    $(CA_CPP_SOURCES:%.cpp=$(BUILD_DIR)/%.o)

CASERVER_APP_OBJECTS := \
    $(CASERVER_APP_CPP_SOURCES:%.cpp=$(BUILD_DIR)/%.o)

# What the IOC component tests link from PVA/: the whole directory when the
# PVA transport is selected (exactly as before), only the data model when it
# is not, so a CA-only build compiles and links no pvAccess transport code.
PVA_LINK_OBJECTS = \
    $(if $(call paras_on,PARAS_PROTO_PVA),$(PVA_CPP_OBJECTS),$(PVA_MODEL_CPP_OBJECTS))

COMMON_CPP_OBJECTS := \
    $(COMMON_CPP_SOURCES:%.cpp=$(BUILD_DIR)/%.o)

COMMON_OSAL_CPP_OBJECTS := \
    $(COMMON_OSAL_CPP_SOURCES:%.cpp=$(BUILD_DIR)/%.o)

OSAL_CPP_OBJECTS := \
    $(OSAL_CPP_SOURCES:%.cpp=$(BUILD_DIR)/%.o)

OSAL_C_OBJECTS := \
    $(OSAL_C_SOURCES:%.c=$(BUILD_DIR)/%.o)

PVASERVER_APP_OBJECTS := \
    $(PVASERVER_APP_CPP_SOURCES:%.cpp=$(BUILD_DIR)/%.o)

PARASIOC_CORE_OBJECTS := \
    $(PARASIOC_CPP_SOURCES:%.cpp=$(BUILD_DIR)/%.o)

PARASIOC_APP_OBJECTS := \
    $(PARASIOC_APP_CPP_SOURCES:%.cpp=$(BUILD_DIR)/%.o)


# ============================================================================
# FREERTOS OBJECTS
# ============================================================================

ifeq ($(OS)$(FREERTOS_PORT),FREERTOSZYNQMP)

    # ZynqMP: kernel and TCP/IP come from the platform libraries.
    FREERTOS_OBJECTS := $(ZYNQMP_OBJECTS)

else ifeq ($(OS),FREERTOS)

    FREERTOS_OBJECTS := \
        $(FREERTOS_KERNEL_OBJECTS) \
        $(FREERTOS_POSIX_OBJECTS) \
        $(FREERTOS_HEAP_OBJECTS) \
        $(FREERTOS_TCP_OBJECTS)

else ifeq ($(OS),UCOS3)

    # RTOS kernel objects linked into every target (historical name).
    FREERTOS_OBJECTS := $(UCOS_OBJECTS)

else ifeq ($(OS),RTEMS)

    # RTEMS start-up and root file system (the kernel comes from the BSP).
    FREERTOS_OBJECTS := $(RTEMS_APP_OBJECTS)

else

    FREERTOS_OBJECTS :=

endif


# ============================================================================
# PVAServerDemo OBJECTS
# ============================================================================

PVASERVER_OBJECTS := \
    $(PVA_CPP_OBJECTS) \
    $(COMMON_CPP_OBJECTS) \
    $(COMMON_OSAL_CPP_OBJECTS) \
    $(OSAL_CPP_OBJECTS) \
    $(OSAL_C_OBJECTS) \
    $(FREERTOS_OBJECTS) \
    $(PARASIOC_CORE_OBJECTS) \
    $(PVASERVER_APP_OBJECTS)


# ============================================================================
# CAPVAServerDemo OBJECTS (both protocols: PVAServerDemo without its main())
# ============================================================================

CAPVASERVER_OBJECTS := \
    $(filter-out $(BUILD_DIR)/Demo/PVAServerDemo/main.o,$(PVASERVER_OBJECTS)) \
    $(CA_CPP_OBJECTS) \
    $(BUILD_DIR)/Demo/CAPVAServerDemo/main.o


# ============================================================================
# CAServerDemo OBJECTS (no pvAccess transport: data model only)
# ============================================================================

CASERVER_OBJECTS := \
    $(PVA_MODEL_CPP_OBJECTS) \
    $(CA_CPP_OBJECTS) \
    $(COMMON_CPP_OBJECTS) \
    $(COMMON_OSAL_CPP_OBJECTS) \
    $(OSAL_CPP_OBJECTS) \
    $(OSAL_C_OBJECTS) \
    $(FREERTOS_OBJECTS) \
    $(PARASIOC_CORE_OBJECTS) \
    $(CASERVER_APP_OBJECTS)


# ============================================================================
# PARASIOCTest OBJECTS
# ============================================================================

PARASIOC_OBJECTS := \
    $(PVA_CPP_OBJECTS) \
    $(COMMON_CPP_OBJECTS) \
    $(COMMON_OSAL_CPP_OBJECTS) \
    $(OSAL_CPP_OBJECTS) \
    $(OSAL_C_OBJECTS) \
    $(FREERTOS_OBJECTS) \
    $(PARASIOC_CORE_OBJECTS) \
    $(PARASIOC_APP_OBJECTS)


# ============================================================================
# DEPENDENCIES
# ============================================================================

DEPENDENCIES := \
    $(PVASERVER_OBJECTS:.o=.d) \
    $(PARASIOC_OBJECTS:.o=.d) \
    $(CASERVER_OBJECTS:.o=.d) \
    $(BUILD_DIR)/Demo/CAPVAServerDemo/main.d


# ============================================================================
# FINAL FLAGS
# ============================================================================

# Log level for every OS: make PARAS_LOG_LEVEL=2 (0 ERROR, 1 WARN = default,
# 2 INFO, 3 DEBUG, 4 TRACE, 5 off). Changing it needs a clean build.
PARAS_LOG_LEVEL ?=
LOG_DEFINES := $(if $(PARAS_LOG_LEVEL),-DPARAS_LOG_LEVEL=$(PARAS_LOG_LEVEL))

CPPFLAGS := \
    $(COMMON_INCLUDES) \
    $(OS_INCLUDES) \
    $(OS_DEFINES) \
    $(LOG_DEFINES) \
    $(if $(call paras_on,PARAS_PROTO_SPVA),$(SPVA_DEFINES))

CFLAGS := \
    $(COMMON_CFLAGS) \
    $(OS_CFLAGS)

CXXFLAGS := \
    $(COMMON_CXXFLAGS) \
    $(OS_CXXFLAGS)

LDFLAGS := \
    $(OS_LDFLAGS)

LDLIBS := \
    $(OS_LDLIBS) \
    $(if $(call paras_on,PARAS_PROTO_SPVA),$(SPVA_LDLIBS))


# ============================================================================
# DEFAULT TARGET
# ============================================================================

.PHONY: all

ifneq ($(call paras_on,PARAS_PROTO_PVA),y)
TARGETS := $(filter-out $(PVASERVER_TARGET) $(PARASIOC_TARGET),$(TARGETS))
endif

# CAServerDemo: Linux, FreeRTOS, uC/OS-III and RTEMS start-up (on RTEMS it
# uses Demo/PVAServerDemo/rtems_init.c, which calls main()).
ifeq ($(call paras_on,PARAS_PROTO_CA),y)
TARGETS += $(CASERVER_TARGET)
endif
# Both protocols in one image (Linux, FreeRTOS, uC/OS-III, RTEMS start-up).
ifeq ($(call paras_on,PARAS_PROTO_PVA)$(call paras_on,PARAS_PROTO_CA),yy)
TARGETS += $(CAPVASERVER_TARGET)
endif

all: $(TARGETS) $(PARAS_GENERATED_DBD) $(if $(and $(call paras_on,PARAS_PROTO_CA),$(filter-out ZEPHYR,$(OS))),$(CA_CPP_OBJECTS))

# ---- Zephyr: export the component selection to the Zephyr CMake build ------------
# Writes $(BUILD_DIR)/paras_zephyr.cmake (PARAS_SOURCES: the PVAServerDemo
# image's sources, relative to the PARAS root; the generated include folder
# and DBD), plus paras_config.h and parasSupport.dbd. Only rewritten when the
# content changes. Demo/PVAServerDemo/zephyr/CMakeLists.txt runs this at
# configure time with its BUILD_DIR, so several Zephyr builds do not clash.
ZEPHYR_EXPORT := $(BUILD_DIR)/paras_zephyr.cmake
ZEPHYR_SOURCES = $(sort \
    $(PVA_CPP_SOURCES) $(COMMON_CPP_SOURCES) $(COMMON_OSAL_CPP_SOURCES) \
    $(OSAL_CPP_SOURCES) $(PARASIOC_CPP_SOURCES) $(PVASERVER_APP_CPP_SOURCES))

.PHONY: zephyr-export
zephyr-export: $(PARAS_CONFIG_HEADER) $(PARAS_GENERATED_DBD)
ifneq ($(OS),ZEPHYR)
	$(error zephyr-export needs OS=ZEPHYR)
endif
ifneq ($(call paras_on,PARAS_PROTO_PVA)$(call paras_on,PARAS_PROTO_CA),y)
	$(error The Zephyr image is PVAServerDemo for now: use PARAS_PROTO_PVA=y PARAS_PROTO_CA=n (e.g. PARAS_CONFIG=config/pva.config). Channel Access on Zephyr comes next)
endif
	@mkdir -p $(dir $(ZEPHYR_EXPORT))
	@{ \
	  echo '# Generated by make OS=ZEPHYR zephyr-export (Makefile). Do not edit.'; \
	  echo 'set(PARAS_VERSION "$(PARAS_VERSION)")'; \
	  echo 'set(PARAS_CONFIG_USED "$(PARAS_CONFIG)")'; \
	  echo 'set(PARAS_GENERATED_INCLUDE_DIR "$(abspath $(PARAS_GENERATED_DIR))")'; \
	  echo 'set(PARAS_GENERATED_DBD "$(abspath $(PARAS_GENERATED_DBD))")'; \
	  echo 'set(PARAS_SOURCES'; \
	  $(foreach f,$(ZEPHYR_SOURCES),echo '    $(f)';) \
	  echo ')'; \
	} > $(ZEPHYR_EXPORT).tmp
	@if cmp -s $(ZEPHYR_EXPORT).tmp $(ZEPHYR_EXPORT); then rm -f $(ZEPHYR_EXPORT).tmp; \
	 else mv $(ZEPHYR_EXPORT).tmp $(ZEPHYR_EXPORT); echo " GEN $(ZEPHYR_EXPORT)"; fi

ifeq ($(OS),ZEPHYR)
all: zephyr-export
endif


# ============================================================================
# INDIVIDUAL TARGETS
# ============================================================================

.PHONY: pvaserver parasioc

pvaserver: $(PVASERVER_TARGET)

parasioc: $(PARASIOC_TARGET)


# ============================================================================
# LINK PVAServerDemo
# ============================================================================

$(PVASERVER_TARGET): $(PVASERVER_OBJECTS)

	@mkdir -p $(dir $@)

	@echo
	@echo "------------------------------------------------------------"
	@echo " Linking PVAServerDemo"
	@echo " OS = $(OS)"
	@echo "------------------------------------------------------------"

	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)

	@echo
	@echo "============================================================"
	@echo " PVAServerDemo build successful"
	@echo " Target : $@"
	@echo "============================================================"
	@echo


# ============================================================================
# LINK CAServerDemo
# ============================================================================

# Sources of CAServerDemo for an IDE project (e.g. Vitis for the BZ10V2), for
# the selected configuration and OS:
#   make -s OS=LINUX PARAS_CONFIG=config/ca.config print-ca-sources
# (for a FreeRTOS board, replace OSAL/Linux/* by OSAL/FreeRTOS/*).
.PHONY: print-ca-sources
print-ca-sources:
	@$(foreach o,$(CASERVER_OBJECTS),echo $(firstword $(wildcard $(o:$(BUILD_DIR)/%.o=%.cpp) $(o:$(BUILD_DIR)/%.o=%.c)));)

.PHONY: caserver
caserver: $(CASERVER_TARGET)

$(CASERVER_TARGET): $(CASERVER_OBJECTS)
	@mkdir -p $(dir $@)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
	@echo " CAServerDemo build successful: $@"


# ============================================================================
# LINK CAPVAServerDemo
# ============================================================================

.PHONY: capvaserver
capvaserver: $(CAPVASERVER_TARGET)

$(CAPVASERVER_TARGET): $(CAPVASERVER_OBJECTS)
	@mkdir -p $(dir $@)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
	@echo " CAPVAServerDemo build successful: $@"


# ============================================================================
# Driver bring-up program on the board (ZynqMP): ZYNQMP_TEST_SRC=<file.cpp>
# Its main() runs as the FreeRTOS task "drvtest" (paras_test_start.cpp),
# linked against the PARAS objects of this configuration (HAL, drivers, OSAL
# ...: only what the program uses ends up in the image). docs/HAL.md section 7.
# ============================================================================
ifeq ($(OS)$(FREERTOS_PORT),FREERTOSZYNQMP)
ifneq ($(ZYNQMP_TEST_SRC),)
DRVTEST_TARGET := $(BUILD_DIR)/drvtest
DRVTEST_LIB := $(BUILD_DIR)/libparas-drvtest.a
DRVTEST_LIB_OBJECTS := $(filter-out $(BUILD_DIR)/Demo/% $(ZYNQMP_DIR)/paras_start.o $(ZYNQMP_DIR)/paras_fault.o $(ZYNQMP_DIR)/rootfs_tar.o,$(CAPVASERVER_OBJECTS))

$(DRVTEST_LIB): $(DRVTEST_LIB_OBJECTS)
	@rm -f $@
	$(AR) rcs $@ $^

$(ZYNQMP_DIR)/drvtest_app.o: $(ZYNQMP_TEST_SRC) | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	@echo " CXX $< (test program)"
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Dmain=paras_test_main -c $< -o $@

$(ZYNQMP_DIR)/paras_test_start.o: $(ZYNQMP_START_DIR)/paras_test_start.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	@echo " CXX $<"
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -DPARAS_TEST_PRIORITY=$(ZYNQMP_TEST_PRIORITY) \
	    -DPARAS_TEST_ARGS='"$(ZYNQMP_TEST_ARGS)"' -c $< -o $@

$(DRVTEST_TARGET): $(ZYNQMP_DIR)/drvtest_app.o $(ZYNQMP_DIR)/paras_test_start.o $(ZYNQMP_DIR)/paras_fault.o $(ZYNQMP_DIR)/rootfs_tar.o $(DRVTEST_LIB)
	$(CXX) $(LDFLAGS) -o $@ $(filter %.o,$^) \
	    $(ZYNQMP_FORCE_SYMBOLS) -Wl,--start-group $(DRVTEST_LIB) $(ZYNQMP_LIBS) -lstdc++ -lm -lc -lgcc -Wl,--end-group
	@echo " driver test build successful: $@ (task drvtest, priority $(ZYNQMP_TEST_PRIORITY))"

.PHONY: zynqmp-test
zynqmp-test: $(DRVTEST_TARGET)
else
.PHONY: zynqmp-test
zynqmp-test:
	@echo "zynqmp-test: set ZYNQMP_TEST_SRC=<your test .cpp> (docs/HAL.md section 7)"; exit 1
endif
endif

# The same test program on the PC (sim backend): make OS=LINUX test-drvtest
ifeq ($(OS),LINUX)
DRVTEST_PC_SRC ?= examples/hal/bz10v2-axidma/dma_test.cpp
DRVTEST_PC_BOARD ?= examples/hal/bz10v2-axidma/board-sim.hal
$(BUILD_DIR)/dma_test: $(DRVTEST_PC_SRC) $(BUILD_DIR)/libparas-framework.a | $(PARAS_CONFIG_HEADER)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< -o $@ $(LDFLAGS) $(BUILD_DIR)/libparas-framework.a $(LDLIBS)
test-drvtest: $(BUILD_DIR)/dma_test
	./$(BUILD_DIR)/dma_test $(DRVTEST_PC_BOARD)
.PHONY: test-drvtest
endif


# ============================================================================
# LINK PARASIOCTest
# ============================================================================

$(PARASIOC_TARGET): $(PARASIOC_OBJECTS)

	@mkdir -p $(dir $@)

	@echo
	@echo "------------------------------------------------------------"
	@echo " Linking PARASIOCTest"
	@echo " OS = $(OS)"
	@echo "------------------------------------------------------------"

	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)

	@echo
	@echo "============================================================"
	@echo " PARASIOCTest build successful"
	@echo " Target : $@"
	@echo "============================================================"
	@echo


# ============================================================================
# COMMON C++ BUILD RULE
# ============================================================================

# The generated configuration header must exist before any compile; -MMD
# then records which objects really depend on it.
$(BUILD_DIR)/%.o: %.cpp | $(PARAS_CONFIG_HEADER)

	@mkdir -p $(dir $@)

	@echo " CXX $<"

	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@


# Mbed TLS library sources (PARAS_TLS_BACKEND=mbedtls): its own include
# paths and PARAS's configuration, the target's CPU flags, no PARAS warnings.
MBEDTLS_INPUTS := $(BUILD_DIR)/mbedtls/build.inputs
ifneq ($(MBEDTLS_OBJECTS),)
$(call paras_inputs,$(MBEDTLS_INPUTS),$(or $(MBEDTLS_CPU_CFLAGS),$(OS_CFLAGS)) $(filter -DPARAS_MBEDTLS_%,$(SPVA_DEFINES)) $(MBEDTLS_DIR))
endif
$(BUILD_DIR)/mbedtls/%.o: $(MBEDTLS_DIR)/library/%.c $(MBEDTLS_CONFIG) $(MBEDTLS_INPUTS)
	@mkdir -p $(dir $@)
	@echo " CC  mbedtls/$(notdir $<)"
	$(CC) $(COMMON_CFLAGS) -O2 $(or $(MBEDTLS_CPU_CFLAGS),$(OS_CFLAGS)) -I$(MBEDTLS_DIR)/include -I$(MBEDTLS_DIR)/library \
	    -DMBEDTLS_CONFIG_FILE='"$(MBEDTLS_CONFIG)"' $(filter -DPARAS_MBEDTLS_%,$(SPVA_DEFINES)) -c $< -o $@


# ============================================================================
# OSAL / APPLICATION C BUILD RULE
# ============================================================================

$(BUILD_DIR)/OSAL/%.o: OSAL/%.c

	@mkdir -p $(dir $@)

	@echo " CC  $<"

	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@


# ============================================================================
# FREERTOS KERNEL
# ============================================================================

ifeq ($(OS),FREERTOS)

$(BUILD_DIR)/FreeRTOS/Kernel/%.o: $(KERNEL_DIR)/%.c

	@mkdir -p $(dir $@)

	@echo " CC  $<"

	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@


# ============================================================================
# FREERTOS POSIX
# ============================================================================

$(BUILD_DIR)/FreeRTOS/POSIX/%.o: $(FREERTOS_POSIX_DIR)/%.c

	@mkdir -p $(dir $@)

	@echo " CC  $<"

	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@


# ============================================================================
# FREERTOS HEAP
# ============================================================================

$(BUILD_DIR)/FreeRTOS/Heap/%.o: $(KERNEL_DIR)/portable/MemMang/%.c

	@mkdir -p $(dir $@)

	@echo " CC  $<"

	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@


# ============================================================================
# FREERTOS+TCP
# ============================================================================

$(BUILD_DIR)/FreeRTOS/TCP/%.o: $(FREERTOS_PLUS_TCP_DIR)/%.c

	@mkdir -p $(dir $@)

	@echo " CC  $<"

	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

endif


# ============================================================================
# uC/OS-III KERNEL, CPU AND LIBRARY (third-party C; built without warnings)
# ============================================================================

ifeq ($(OS),UCOS3)

$(BUILD_DIR)/uCOS/%.o: $(UCOS_ROOT)/%.c
	@mkdir -p $(dir $@)
	@echo " CC  $<"
	$(CC) $(OS_INCLUDES) $(OS_DEFINES) -g -O2 -w -MMD -MP -c $< -o $@

endif



# ============================================================================
# RTEMS START-UP AND ROOT FILE SYSTEM
# ============================================================================

ifeq ($(OS),RTEMS)

$(BUILD_DIR)/Demo/PVAServerDemo/rtems_init.o: Demo/PVAServerDemo/rtems_init.c
	@mkdir -p $(dir $@)
	@echo " CC  $<"
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

# /paras/ioc.db and /paras/parasSupport.dbd in the target's file system.
$(RTEMS_ROOTFS_TAR): $(RTEMS_ROOTFS_DB) $(PARAS_GENERATED_DBD)
	@echo " TAR $@"
	@rm -rf $(RTEMS_ROOTFS_DIR)/stage
	@mkdir -p $(RTEMS_ROOTFS_DIR)/stage/paras
	@cp $(RTEMS_ROOTFS_DB) $(RTEMS_ROOTFS_DIR)/stage/paras/ioc.db
	@cp $(PARAS_GENERATED_DBD) $(RTEMS_ROOTFS_DIR)/stage/paras/parasSupport.dbd
	@tar --format=ustar --owner=0 --group=0 -cf $@ -C $(RTEMS_ROOTFS_DIR)/stage paras

# Tar image as a C array (od is in coreutils; no xxd needed).
$(RTEMS_ROOTFS_C): $(RTEMS_ROOTFS_TAR)
	@echo " GEN $@"
	@{ \
	  echo '/* Generated from $(RTEMS_ROOTFS_TAR). Do not edit. */'; \
	  echo 'const unsigned char paras_rootfs_tar[] = {'; \
	  od -An -v -tx1 $< | sed -e 's/\([0-9a-f][0-9a-f]\)/0x\1,/g'; \
	  echo '};'; \
	  echo 'const unsigned long paras_rootfs_tar_size = sizeof(paras_rootfs_tar);'; \
	} > $@

$(RTEMS_ROOTFS_DIR)/rootfs_tar.o: $(RTEMS_ROOTFS_C)
	@echo " CC  $<"
	$(CC) $(CFLAGS) -c $< -o $@

endif

# ============================================================================
# DEPENDENCIES
# ============================================================================

-include $(DEPENDENCIES)
# Test objects are built by explicit rules; read their dependency files too,
# so a changed header rebuilds the tests that include it.
-include $(wildcard $(BUILD_DIR)/tests/*.d)
# Every other object with a dependency file (client library, archiver,
# DBLayer, retrieval, ...): a changed header rebuilds whatever includes it.
# Without this, a new virtual in Client/ParasClient.h left ClientCA.o with
# the old vtable (a crash, not a build error).
-include $(filter-out $(DEPENDENCIES),$(shell find $(BUILD_DIR) -name "*.d" 2>/dev/null))


# ============================================================================
# API DOCUMENTATION (Doxygen) AND THE COMMENTING RULES
# ============================================================================
# make docs-api         HTML pages of every file, class and function, from the
#                       /** @brief ... */ comments: build/docs/api/html/index.html
#                       (needs doxygen; graphviz adds the class diagrams).
# make check-comments   the rules of docs/COMMENTING.md: a count of what is
#                       missing; CHECK_COMMENTS_STRICT=YES fails on any.

.PHONY: docs-api check-comments

docs-api:
	python3 tools/api_docs.py .

check-comments:
	python3 tools/check_comments.py $(if $(filter YES,$(CHECK_COMMENTS_STRICT)),--strict) .


# ============================================================================
# CLEAN
# ============================================================================

.PHONY: clean

clean:

	@echo "Cleaning build..."

	rm -rf build


# ============================================================================
# REBUILD
# ============================================================================

.PHONY: rebuild

rebuild: clean all


# ============================================================================
# INFORMATION
# ============================================================================

.PHONY: info

info:

	@echo
	@echo "PARAS Build Configuration"
	@echo "-------------------------"
	@echo "OS              : $(OS)"
	@echo "Build directory : $(BUILD_DIR)"
	@echo "PVA Server      : $(PVASERVER_TARGET)"
	@echo "PARAS IOC Test  : $(PARASIOC_TARGET)"
	@echo "C++             : $(CXX)"
	@echo
# Focused regression tests for hostile array lengths and partial-structure merges.
HOSTILE_TEST_TARGET := $(BUILD_DIR)/HostileInputTest
MERGE_TEST_TARGET := $(BUILD_DIR)/PVValueMergeTest
HOSTILE_TEST_OBJECT := $(BUILD_DIR)/tests/HostileInputTest.o
MERGE_TEST_OBJECT := $(BUILD_DIR)/tests/PVValueMergeTest.o

$(HOSTILE_TEST_OBJECT): tests/HostileInputTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) -I. -IPVA -IOSAL $(OS_INCLUDES) $(OS_DEFINES) $(CXXFLAGS) -c $< -o $@

$(MERGE_TEST_OBJECT): tests/PVValueMergeTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) -I. -IPVA -IOSAL $(OS_INCLUDES) $(OS_DEFINES) $(CXXFLAGS) -c $< -o $@

$(HOSTILE_TEST_TARGET): $(HOSTILE_TEST_OBJECT) $(PVA_CPP_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(MERGE_TEST_TARGET): $(MERGE_TEST_OBJECT) $(BUILD_DIR)/PVA/PVValue.o
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)

# NTScalar -> PVValue converter: every field, overwrite, untouched extras.
CONVERTER_TEST_TARGET := $(BUILD_DIR)/PVValueConverterTest
CONVERTER_TEST_OBJECT := $(BUILD_DIR)/tests/PVValueConverterTest.o
$(CONVERTER_TEST_OBJECT): tests/PVValueConverterTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) -I. $(CXXFLAGS) -c $< -o $@
$(CONVERTER_TEST_TARGET): $(CONVERTER_TEST_OBJECT) $(BUILD_DIR)/PVA/PVValueConverter.o $(BUILD_DIR)/PVA/PVValue.o
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-pvvalue-converter: $(CONVERTER_TEST_TARGET)
	./$(CONVERTER_TEST_TARGET)
.PHONY: test-pvvalue-converter

test-hostile: $(HOSTILE_TEST_TARGET)
	./$(HOSTILE_TEST_TARGET)

test-merge: $(MERGE_TEST_TARGET)
	./$(MERGE_TEST_TARGET)

.PHONY: test-hostile test-merge

FRAME_TEST_TARGET := $(BUILD_DIR)/FrameTest
FRAME_TEST_OBJECT := $(BUILD_DIR)/tests/FrameTest.o
$(FRAME_TEST_OBJECT): tests/FrameTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) -I. -IPVA -IOSAL $(OS_INCLUDES) $(OS_DEFINES) $(CXXFLAGS) -c $< -o $@
$(FRAME_TEST_TARGET): $(FRAME_TEST_OBJECT) $(PVA_CPP_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-frame: $(FRAME_TEST_TARGET)
	./$(FRAME_TEST_TARGET)
.PHONY: test-frame

ifeq ($(OS),LINUX)
TEST_TIMER_DEP := test-timer
endif

# Tests that exercise an optional component run only when it is selected;
# the others are listed by `make test` as skipped.
PARAS_DBD_TEST_REQUIRES := \
    PARAS_RECORD_AI PARAS_RECORD_AO PARAS_RECORD_BI PARAS_RECORD_BO PARAS_RECORD_LONGIN PARAS_RECORD_STRUCTURE \
    PARAS_DEVICE_AI_SOFT PARAS_DEVICE_AI_TEST PARAS_DEVICE_AO_SOFT PARAS_DEVICE_BI_SOFT PARAS_DEVICE_BO_SOFT \
    PARAS_DEVICE_LONGIN_SOFT PARAS_DEVICE_STRUCTURE_SOFT PARAS_SCANNER
paras_all_on = $(if $(strip $(foreach o,$(1),$(if $(call paras_on,$(o)),,x))),,y)

PARAS_COMPONENT_TESTS := test-licenses
PARAS_SKIPPED_TESTS :=
ifeq ($(call paras_on,PARAS_SCANNER),y)
PARAS_COMPONENT_TESTS += test-scanner
else
PARAS_SKIPPED_TESTS += test-scanner(PARAS_SCANNER=n)
endif
ifeq ($(call paras_on,PARAS_SHELL),y)
PARAS_COMPONENT_TESTS += test-console-line-editor
endif
ifeq ($(call paras_on,PARAS_SHELL),y)
PARAS_COMPONENT_TESTS += test-iocshell
ifeq ($(OS),LINUX)
PARAS_COMPONENT_TESTS += test-shell-listrpc
endif
else
PARAS_SKIPPED_TESTS += test-iocshell(PARAS_SHELL=n)
endif
# NTNDArrayTest also checks GET of a frame over a PVAConnection, so it needs
# the PVA transport as well as the ndarray record and device supports.
ifeq ($(call paras_all_on,PARAS_PROTO_PVA PARAS_RECORD_NDARRAY PARAS_DEVICE_NDARRAY_SOFT PARAS_DEVICE_NDARRAY_SIM),y)
PARAS_COMPONENT_TESTS += test-ntndarray
else
PARAS_SKIPPED_TESTS += test-ntndarray(needs-PARAS_PROTO_PVA-PARAS_RECORD_NDARRAY-and-its-device-supports)
endif
ifeq ($(call paras_all_on,PARAS_RECORD_AI PARAS_SCANNER),y)
PARAS_COMPONENT_TESTS += test-epics-semantics
else
PARAS_SKIPPED_TESTS += test-epics-semantics(needs-PARAS_RECORD_AI-and-PARAS_SCANNER)
endif
ifeq ($(call paras_all_on,$(PARAS_DBD_TEST_REQUIRES)),y)
PARAS_COMPONENT_TESTS += test-device-support-dbd
else
PARAS_SKIPPED_TESTS += test-device-support-dbd(needs-default-record/device-set-and-scanner)
endif
# IOC database semantics, MC/DC-oriented (tests/IocSemanticsMcdcTest.cpp).
IOCSEM_TEST_COMPONENTS := PARAS_SCANNER PARAS_RECORD_AI PARAS_DEVICE_AI_SOFT PARAS_RECORD_AO PARAS_DEVICE_AO_SOFT \
    PARAS_RECORD_BI PARAS_DEVICE_BI_SOFT PARAS_RECORD_BO PARAS_DEVICE_BO_SOFT PARAS_RECORD_CALC PARAS_RECORD_FANOUT \
    PARAS_RECORD_DFANOUT PARAS_RECORD_SEQ PARAS_RECORD_STRINGIN PARAS_DEVICE_STRINGIN_SOFT PARAS_RECORD_STRINGOUT \
    PARAS_DEVICE_STRINGOUT_SOFT PARAS_RECORD_LONGIN PARAS_DEVICE_LONGIN_SOFT PARAS_RECORD_MBBI PARAS_DEVICE_MBBI_SOFT \
    PARAS_RECORD_MBBO PARAS_DEVICE_MBBO_SOFT PARAS_RECORD_WAVEFORM PARAS_DEVICE_WAVEFORM_SOFT \
    PARAS_RECORD_CALCOUT PARAS_DEVICE_MBBI_RAW_SOFT PARAS_RECORD_MBBI_DIRECT PARAS_DEVICE_MBBI_DIRECT_RAW_SOFT \
    PARAS_RECORD_MBBO_DIRECT PARAS_DEVICE_MBBO_DIRECT_SOFT
ifeq ($(call paras_all_on,$(IOCSEM_TEST_COMPONENTS)),y)
PARAS_COMPONENT_TESTS += test-parsers-mcdc
ifeq ($(call paras_on,PARAS_PROTO_PVA),y)
PARAS_COMPONENT_TESTS += test-iocsem-mcdc test-access-security
else
PARAS_SKIPPED_TESTS += test-iocsem-mcdc(needs-PVA)
endif
else
PARAS_SKIPPED_TESTS += test-iocsem-mcdc(needs-scanner-and-the-soft-record-set)
endif
# Loads tests/db/paras_all_records.db, so it needs every record and device type
# that database uses, plus the shell.
IOCDB_TEST_COMPONENTS := PARAS_SHELL PARAS_RECORD_AI PARAS_DEVICE_AI_SOFT \
    PARAS_RECORD_AO PARAS_DEVICE_AO_SOFT PARAS_RECORD_LONGIN PARAS_DEVICE_LONGIN_SOFT \
    PARAS_RECORD_LONGOUT PARAS_DEVICE_LONGOUT_SOFT PARAS_RECORD_BI PARAS_DEVICE_BI_SOFT \
    PARAS_RECORD_BO PARAS_DEVICE_BO_SOFT PARAS_RECORD_WAVEFORM PARAS_DEVICE_WAVEFORM_SOFT \
    PARAS_RECORD_STRUCTURE PARAS_DEVICE_STRUCTURE_SOFT PARAS_RECORD_STRUCTURE_ARRAY \
    PARAS_DEVICE_STRUCTURE_ARRAY_SOFT PARAS_RECORD_NDARRAY PARAS_DEVICE_NDARRAY_SOFT \
    PARAS_DEVICE_NDARRAY_SIM
ifeq ($(call paras_all_on,$(IOCDB_TEST_COMPONENTS)),y)
PARAS_COMPONENT_TESTS += test-iocdb
else
PARAS_SKIPPED_TESTS += test-iocdb(needs-shell-and-all-record-types-in-paras_all_records.db)
endif
ifeq ($(call paras_all_on,PARAS_RECORD_AI PARAS_DEVICE_AI_SOFT PARAS_RECORD_BI PARAS_DEVICE_BI_SOFT),y)
PARAS_COMPONENT_TESTS += test-timestamp
else
PARAS_SKIPPED_TESTS += test-timestamp(needs-AI-and-BI-record-and-soft-device-support)
endif
ifeq ($(call paras_all_on,PARAS_RECORD_AI PARAS_DEVICE_AI_SOFT),y)
PARAS_COMPONENT_TESTS += test-value-alarm
else
PARAS_SKIPPED_TESTS += test-value-alarm(needs-AI-record-and-soft-device-support)
endif
ifeq ($(call paras_all_on,PARAS_RECORD_BI PARAS_RECORD_BO PARAS_DEVICE_BI_SOFT PARAS_DEVICE_BO_SOFT),y)
PARAS_COMPONENT_TESTS += test-bibo
else
PARAS_SKIPPED_TESTS += test-bibo(needs-BI-BO-record-and-soft-device-support)
endif

# PVA transport tests run with PARAS_PROTO_PVA=y, CA tests with PARAS_PROTO_CA=y.
PVA_PROTOCOL_TESTS := test-pvawire-mcdc test-hostile test-merge test-pvvalue-converter test-frame test-pva-integration test-pva-rpc test-pva-putget-array test-monitor-registry test-monitor-delivery test-monitor-changed-set test-monitor-queue
CA_PROTOCOL_TESTS := test-ca-wire test-ca-dbr
# The end-to-end test starts CAServerDemo locally, so it runs in the Linux build;
# RTOS targets run it with --target (docs/CA_RTOS_TEST.md).
ifeq ($(OS),LINUX)
CA_PROTOCOL_TESTS += test-ca-e2e test-client-ca test-client-ca-hostile test-ca-server-hostile test-ca-field-sweep
endif
ifeq ($(call paras_on,PARAS_PROTO_PVA),y)
PARAS_PROTOCOL_TESTS := $(PVA_PROTOCOL_TESTS)
else
PARAS_PROTOCOL_TESTS :=
PARAS_SKIPPED_TESTS += pva-transport-tests(PARAS_PROTO_PVA=n)
endif
ifeq ($(call paras_on,PARAS_PROTO_CA),y)
PARAS_PROTOCOL_TESTS += $(CA_PROTOCOL_TESTS)
ifeq ($(call paras_on,PARAS_PROTO_PVA),y)
ifeq ($(OS),LINUX)
PARAS_PROTOCOL_TESTS += test-capva-e2e test-pva-server-hostile test-client-pva test-client-pva-hostile test-client-api-mcdc test-client-tools test-full-db test-port-fallback test-monitor-overrun
endif
else
ifneq ($(and $(filter LINUX,$(OS)),$(call paras_on,PARAS_CLIENT),$(call paras_on,PARAS_CLIENT_TOOLS)),)
PARAS_PROTOCOL_TESTS += test-full-db
endif
endif
else
PARAS_SKIPPED_TESTS += ca-tests(PARAS_PROTO_CA=n)
endif

# Secure PVA (PARAS_PROTO_SPVA, Linux): settings unit test and the TLS end-to-end
# test against PVAServerDemo (docs/SPVA.md).
ifeq ($(call paras_on,PARAS_PROTO_SPVA),y)
PARAS_PROTOCOL_TESTS += test-spva-config test-cert-status test-spva test-spva-client
else
PARAS_SKIPPED_TESTS += spva-tests(PARAS_PROTO_SPVA=n)
endif


# SNTP client and entropyShow: Linux with the IOC shell.
ifneq ($(and $(filter LINUX,$(OS)),$(call paras_on,PARAS_SHELL)),)
PARAS_COMPONENT_TESTS += test-timesync test-entropy-show
else
PARAS_SKIPPED_TESTS += timesync-entropy-tests(needs-Linux-and-PARAS_SHELL)
endif

# HAL and drivers (sim backend): unit test always, IOC test with PVA and the client tools.
ifneq ($(and $(filter sim,$(PARAS_HAL_BACKEND)),$(call paras_on,PARAS_DRIVER_AXIDMA)),)
PARAS_COMPONENT_TESTS += test-hal test-drvtest
ifneq ($(and $(call paras_on,PARAS_DEVICE_AAO_DRIVER),$(call paras_on,PARAS_DEVICE_AAO_SOFT),$(call paras_on,PARAS_DEVICE_WAVEFORM_DRIVER),$(call paras_on,PARAS_SCANNER)),)
PARAS_COMPONENT_TESTS += test-driver-array
endif
ifneq ($(and $(call paras_on,PARAS_PROTO_PVA),$(call paras_on,PARAS_CLIENT_TOOLS),$(call paras_on,PARAS_DEVICE_LONGIN_DRIVER),$(call paras_on,PARAS_DEVICE_STRINGIN_DRIVER),$(call paras_on,PARAS_DEVICE_WAVEFORM_DRIVER),$(call paras_on,PARAS_DEVICE_MBBO_DRIVER),$(call paras_on,PARAS_DEVICE_MBBI_DRIVER),$(call paras_on,PARAS_DEVICE_BO_DRIVER),$(call paras_on,PARAS_DEVICE_BI_DRIVER),$(call paras_on,PARAS_DEVICE_AI_DRIVER),$(call paras_on,PARAS_DEVICE_LONGOUT_DRIVER)),)
PARAS_COMPONENT_TESTS += test-hal-ioc
endif
else
PARAS_SKIPPED_TESTS += hal-tests(PARAS_DRIVER_AXIDMA=n)
endif
ifneq ($(and $(filter sim,$(PARAS_HAL_BACKEND)),$(call paras_on,PARAS_DRIVER_LLRF)),)
PARAS_COMPONENT_TESTS += test-clk104
ifneq ($(and $(call paras_on,PARAS_PROTO_PVA),$(call paras_on,PARAS_CLIENT_TOOLS),$(call paras_on,PARAS_DEVICE_LONGIN_DRIVER),$(call paras_on,PARAS_DEVICE_STRINGIN_DRIVER),$(call paras_on,PARAS_DEVICE_MBBO_DRIVER),$(call paras_on,PARAS_DEVICE_MBBI_DRIVER),$(call paras_on,PARAS_DEVICE_BO_DRIVER),$(call paras_on,PARAS_DEVICE_BI_DRIVER),$(call paras_on,PARAS_DEVICE_AI_DRIVER),$(call paras_on,PARAS_DEVICE_LONGOUT_DRIVER)),)
PARAS_COMPONENT_TESTS += test-llrf-clock-ioc
endif
else
PARAS_SKIPPED_TESTS += clk104-tests(PARAS_DRIVER_LLRF=n)
endif
test-hal-ioc: $(BUILD_DIR)/paras-ioc client-tools
	bash tests/hal_ioc_test.sh $(BUILD_DIR)
.PHONY: test-hal-ioc

test: check-portability check-hal $(PARAS_PROTOCOL_TESTS) $(PARAS_COMPONENT_TESTS) test-record-limits test-monitor-deadband test-record-convert test-calc-engine test-factory-validation $(if $(filter LINUX,$(OS)),test-menuconfig) $(TEST_TIMER_DEP)
	@$(foreach t,$(PARAS_SKIPPED_TESTS),echo "SKIPPED: $(t)";)
.PHONY: test


# SNTP client and entropyShow (Framework/ParasTimeSync.cpp, ParasEntropyShow.cpp):
# a fake NTP server in the test process; measurements and the shell command.
TIMESYNC_TEST_TARGET := $(BUILD_DIR)/TimeSyncTest
$(BUILD_DIR)/tests/TimeSyncTest.o: tests/TimeSyncTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(TIMESYNC_TEST_TARGET): $(BUILD_DIR)/tests/TimeSyncTest.o $(BUILD_DIR)/libparas-framework.a
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-timesync: $(TIMESYNC_TEST_TARGET)
	./$(TIMESYNC_TEST_TARGET)
ENTROPY_SHOW_TEST_TARGET := $(BUILD_DIR)/EntropyShowTest
$(BUILD_DIR)/tests/EntropyShowTest.o: tests/EntropyShowTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(ENTROPY_SHOW_TEST_TARGET): $(BUILD_DIR)/tests/EntropyShowTest.o $(BUILD_DIR)/libparas-framework.a
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
# makeApp.py end to end: -t ioc, app and driver generated, built against this
# tree and run (the driver's own test, then its IOC on the sim model over PVA).
.PHONY: test-makeapp
test-makeapp: libs client-tools $(if $(filter LINUX,$(OS)),bins)
	python3 tests/makeapp_test.py
ifeq ($(OS),LINUX)
test: test-makeapp
endif

test-entropy-show: $(ENTROPY_SHOW_TEST_TARGET)
	./$(ENTROPY_SHOW_TEST_TARGET)
.PHONY: test-timesync test-entropy-show

# HAL, driver layer and AXI DMA on the sim backend (tests/HalTest.cpp, docs/HAL.md).
HAL_TEST_TARGET := $(BUILD_DIR)/HalTest
$(BUILD_DIR)/tests/HalTest.o: tests/HalTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(HAL_TEST_TARGET): $(BUILD_DIR)/tests/HalTest.o $(BUILD_DIR)/libparas-framework.a
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-hal: $(HAL_TEST_TARGET)
	./$(HAL_TEST_TARGET)
.PHONY: test-hal

# Array outputs into a driver: aao with DTYP "Driver" (tests/DriverArrayTest.cpp).
DRIVER_ARRAY_TEST_TARGET := $(BUILD_DIR)/DriverArrayTest
$(BUILD_DIR)/tests/DriverArrayTest.o: tests/DriverArrayTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(DRIVER_ARRAY_TEST_TARGET): $(BUILD_DIR)/tests/DriverArrayTest.o $(BUILD_DIR)/libparas-framework.a | $(PARAS_GENERATED_DBD)
	$(CXX) $(LDFLAGS) -o $@ $(BUILD_DIR)/tests/DriverArrayTest.o $(BUILD_DIR)/libparas-framework.a $(LDLIBS)
test-driver-array: $(DRIVER_ARRAY_TEST_TARGET)
	./$(DRIVER_ARRAY_TEST_TARGET)
.PHONY: test-driver-array

# CLK104 chips, card and the llrf-clock driver on the sim card (tests/Clk104Test.cpp).
CLK104_TEST_TARGET := $(BUILD_DIR)/Clk104Test
$(BUILD_DIR)/tests/Clk104Test.o: tests/Clk104Test.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(CLK104_TEST_TARGET): $(BUILD_DIR)/tests/Clk104Test.o $(BUILD_DIR)/libparas-framework.a
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-clk104: $(CLK104_TEST_TARGET)
	./$(CLK104_TEST_TARGET)
.PHONY: test-clk104
test-llrf-clock-ioc: $(BUILD_DIR)/paras-ioc client-tools
	bash tests/llrf_clock_ioc_test.sh $(BUILD_DIR)
.PHONY: test-llrf-clock-ioc

# The zynqmp backend has no host compiler: check its syntax and types against
# the FreeRTOS/Xilinx declarations it uses (tests/halstub).
check-hal:
	$(CXX) -std=c++11 -Wall -Wextra -Werror -fsyntax-only -Itests/halstub -IHal Hal/HalZynqMP.cpp
	@echo "check-hal: Hal/HalZynqMP.cpp compiles against the FreeRTOS/Xilinx API"
.PHONY: check-hal

# Display/control/alarm limits built by PVRecordFactory (data model; runs in
# every protocol configuration). Expected values match EPICS softIocPVA.
RECORD_LIMITS_TEST_TARGET := $(BUILD_DIR)/RecordLimitsTest
$(BUILD_DIR)/tests/RecordLimitsTest.o: tests/RecordLimitsTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(RECORD_LIMITS_TEST_TARGET): $(BUILD_DIR)/tests/RecordLimitsTest.o $(PVA_MODEL_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-record-limits: $(RECORD_LIMITS_TEST_TARGET)
	./$(RECORD_LIMITS_TEST_TARGET)
.PHONY: test-record-limits


# EPICS monitor semantics (MDEL/ADEL, alarm events) used by PARASIOC.
MONITOR_DEADBAND_TEST_TARGET := $(BUILD_DIR)/MonitorDeadbandTest
$(BUILD_DIR)/tests/MonitorDeadbandTest.o: tests/MonitorDeadbandTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(MONITOR_DEADBAND_TEST_TARGET): $(BUILD_DIR)/tests/MonitorDeadbandTest.o $(BUILD_DIR)/PVA/PVValue.o
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-monitor-deadband: $(MONITOR_DEADBAND_TEST_TARGET)
	./$(MONITOR_DEADBAND_TEST_TARGET)
.PHONY: test-monitor-deadband


# ai/ao conversions and multi-bit binary helpers (EPICS formulas).
RECORD_CONVERT_TEST_TARGET := $(BUILD_DIR)/RecordConvertTest
$(BUILD_DIR)/tests/RecordConvertTest.o: tests/RecordConvertTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(RECORD_CONVERT_TEST_TARGET): $(BUILD_DIR)/tests/RecordConvertTest.o $(BUILD_DIR)/RecordSupport/MbbRecordSupport.o $(PVA_MODEL_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-record-convert: $(RECORD_CONVERT_TEST_TARGET)
	./$(RECORD_CONVERT_TEST_TARGET)
.PHONY: test-record-convert

# calc expressions (EPICS precedence and functions) and database link text.
CALC_ENGINE_TEST_TARGET := $(BUILD_DIR)/CalcEngineTest
$(BUILD_DIR)/tests/CalcEngineTest.o: tests/CalcEngineTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(CALC_ENGINE_TEST_TARGET): $(BUILD_DIR)/tests/CalcEngineTest.o $(BUILD_DIR)/IOC/CalcEngine.o $(BUILD_DIR)/IOC/DbLink.o $(BUILD_DIR)/IOC/Json.o
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-calc-engine: $(CALC_ENGINE_TEST_TARGET)
	./$(CALC_ENGINE_TEST_TARGET)
.PHONY: test-calc-engine

# Secure PVA: settings from the environment (PVA/Spva/SpvaConfig).
SPVA_CONFIG_TEST_TARGET := $(BUILD_DIR)/SpvaConfigTest
$(BUILD_DIR)/tests/SpvaConfigTest.o: tests/SpvaConfigTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(SPVA_CONFIG_TEST_TARGET): $(BUILD_DIR)/tests/SpvaConfigTest.o $(BUILD_DIR)/PVA/Spva/SpvaConfig.o
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-spva-config: $(SPVA_CONFIG_TEST_TARGET)
	cd $(BUILD_DIR) && ./$(notdir $(SPVA_CONFIG_TEST_TARGET))
# Certificate-status classification (PVA/Spva/CertStatus).
CERT_STATUS_TEST_TARGET := $(BUILD_DIR)/CertStatusTest
$(BUILD_DIR)/tests/CertStatusTest.o: tests/CertStatusTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(CERT_STATUS_TEST_TARGET): $(BUILD_DIR)/tests/CertStatusTest.o $(BUILD_DIR)/PVA/Spva/CertStatus.o
	$(CXX) $(LDFLAGS) -o $@ $^ $(SPVA_LDLIBS)
test-cert-status: $(CERT_STATUS_TEST_TARGET)
	./$(CERT_STATUS_TEST_TARGET)
# Certificate status (phase 2): FakePvacms serves CERT:STATUS PVs with OCSP
# responses signed by the test CA; tests/spva_status_test.py drives them.
FAKE_PVACMS_TARGET := $(BUILD_DIR)/FakePvacms
$(BUILD_DIR)/tests/spva/FakePvacms.o: tests/spva/FakePvacms.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(FAKE_PVACMS_TARGET): $(BUILD_DIR)/tests/spva/FakePvacms.o $(PVA_CPP_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)

# TLS clients from Python's ssl module, test PKI from the cryptography package.
# Needs Python >= 3.7 and cryptography >= 3.1 (CentOS/RHEL 8: SPVA_PYTHON=python3.9).
SPVA_PYTHON ?= python3
ifeq ($(PARAS_TLS_BACKEND)$(call paras_on,PARAS_PROTO_SPVA),mbedtlsy)
# Mbed TLS build on Linux: the boards' TLS code against the same clients (PEM
# identities; no certificate status, so no spva_status_test).
test-spva: $(PVASERVER_TARGET) $(PARAS_GENERATED_DBD)
	PARAS_SPVA_BACKEND=mbedtls $(SPVA_PYTHON) tests/spva_test.py ./$(PVASERVER_TARGET) $(PARAS_GENERATED_DBD)
	PARAS_SPVA_BACKEND=mbedtls PARAS_SPVA_SINGLE_LEVEL=1 $(SPVA_PYTHON) tests/spva_test.py ./$(PVASERVER_TARGET) $(PARAS_GENERATED_DBD)
	PARAS_SPVA_BACKEND=mbedtls PARAS_SPVA_KEY=rsa $(SPVA_PYTHON) tests/spva_test.py ./$(PVASERVER_TARGET) $(PARAS_GENERATED_DBD)
else ifeq ($(call paras_on,PARAS_PROTO_SPVA),y)
test-spva: $(PVASERVER_TARGET) $(PARAS_GENERATED_DBD)
	$(SPVA_PYTHON) tests/spva_test.py ./$(PVASERVER_TARGET) $(PARAS_GENERATED_DBD)
	PARAS_SPVA_SINGLE_LEVEL=1 $(SPVA_PYTHON) tests/spva_test.py ./$(PVASERVER_TARGET) $(PARAS_GENERATED_DBD)
	$(MAKE) --no-print-directory $(FAKE_PVACMS_TARGET)
	$(SPVA_PYTHON) tests/spva_status_test.py ./$(PVASERVER_TARGET) $(PARAS_GENERATED_DBD) ./$(FAKE_PVACMS_TARGET)
else
test-spva:
	@echo "$@: not built (needs PARAS_PROTO_SPVA=y, OS=LINUX; see docs/SPVA.md)"
endif
# Secure PVA in the PARAS client (OpenSSL): the client tools against
# PVAServerDemo with TLS and FakePvacms (tests/spva_client_test.py).
ifeq ($(PARAS_TLS_BACKEND)$(call paras_on,PARAS_PROTO_SPVA),openssly)
# With build/LINUX_MBEDTLS/PVAServerDemo present (make PARAS_TLS_BACKEND=mbedtls
# MBEDTLS_DIR=...), also against the Mbed TLS server the boards run.
test-spva-client: $(PVASERVER_TARGET) $(FAKE_PVACMS_TARGET) $(BUILD_DIR)/paras-client $(PARAS_GENERATED_DBD)
	$(if $(wildcard build/LINUX_MBEDTLS/PVAServerDemo),PARAS_SPVA_MBED_SERVER=build/LINUX_MBEDTLS/PVAServerDemo) \
	$(SPVA_PYTHON) tests/spva_client_test.py $(BUILD_DIR) $(PARAS_GENERATED_DBD)
	PARAS_SPVA_SINGLE_LEVEL=1 PARAS_SPVA_KEY=rsa $(SPVA_PYTHON) tests/spva_client_test.py $(BUILD_DIR) $(PARAS_GENERATED_DBD)
else
test-spva-client:
	@echo "$@: not built (needs PARAS_PROTO_SPVA=y with OpenSSL, OS=LINUX; see docs/SPVA.md)"
endif
.PHONY: test-spva-config test-cert-status test-spva test-spva-client


# PVRecordFactory input validation and PVDatabase::withRecords lock release.
FACTORY_VALIDATION_TEST_TARGET := $(BUILD_DIR)/RecordFactoryValidationTest
$(BUILD_DIR)/tests/RecordFactoryValidationTest.o: tests/RecordFactoryValidationTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(FACTORY_VALIDATION_TEST_TARGET): $(BUILD_DIR)/tests/RecordFactoryValidationTest.o $(PVA_MODEL_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-factory-validation: $(FACTORY_VALIDATION_TEST_TARGET)
	./$(FACTORY_VALIDATION_TEST_TARGET)
.PHONY: test-factory-validation

# PARAS client core (Client/): CA provider, against a running PARAS CA server.
CLIENT_CPP_SOURCES := Client/ParasClient.cpp Client/ClientCA.cpp Client/ClientPVA.cpp CA/CAWire.cpp CA/CADbr.cpp
# pvAccess provider: reuses the PVA codec (wire format, values, search messages).
CLIENT_PVA_CODEC_SOURCES := PVA/PVAWire.cpp PVA/PVValue.cpp PVA/TypeDef.cpp PVA/BufferReader.cpp \
    PVA/BufferWriter.cpp PVA/Serialization.cpp PVA/PVASearchRequest.cpp PVA/PVASearchResponse.cpp \
    PVA/BitSet.cpp PVA/PVABeacon.cpp
# Secure PVA client (PARAS_PROTO_SPVA=y, OpenSSL): the TLS context and socket
# shared with the server, and the status monitor of server certificates.
CLIENT_SPVA_SOURCES := $(if $(call paras_on,PARAS_PROTO_SPVA),$(if $(filter mbedtls,$(PARAS_TLS_BACKEND)),,\
    PVA/Spva/SpvaConfig.cpp PVA/Spva/X509Info.cpp PVA/Spva/TlsContext.cpp PVA/Spva/TlsSocket.cpp \
    PVA/Spva/CertStatus.cpp PVA/Spva/CertStatusMonitor.cpp))
CLIENT_CPP_OBJECTS := $(patsubst %.cpp,$(BUILD_DIR)/%.o,$(CLIENT_CPP_SOURCES) $(CLIENT_PVA_CODEC_SOURCES) $(CLIENT_SPVA_SOURCES))

# Command-line tools on the client (PARAS_CLIENT_TOOLS, Linux): one program,
# paras-client, and a hard link per tool name (the name selects the tool).
CLIENT_TOOLS_TARGET := $(BUILD_DIR)/paras-client
CLIENT_TOOL_NAMES := paras-caget paras-caput paras-camonitor paras-cainfo \
                     paras-pvget paras-pvput paras-pvmonitor paras-pvinfo paras-pvcall
CLIENT_TOOLS_ENABLED := $(and $(filter LINUX,$(OS)),$(call paras_on,PARAS_CLIENT),$(call paras_on,PARAS_CLIENT_TOOLS))
$(BUILD_DIR)/client-tools/paras_client_tools.o: Client/tools/paras_client_tools.cpp Client/ParasClient.h VERSION | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -IClient -DPARAS_VERSION_STRING='"$(PARAS_VERSION)"' -c $< -o $@
$(CLIENT_TOOLS_TARGET): $(BUILD_DIR)/client-tools/paras_client_tools.o $(CLIENT_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
	@for n in $(CLIENT_TOOL_NAMES); do ln -f $@ $(BUILD_DIR)/$$n; done
ifneq ($(CLIENT_TOOLS_ENABLED),)
all: $(CLIENT_TOOLS_TARGET)
client-tools: $(CLIENT_TOOLS_TARGET)
# libParasClient.a: the native client library for applications built
# outside this Makefile that predate lib/<OS>/libparas-client.a (paras-apps
# links lib/LINUX instead). Same objects as the client tools, so it
# always matches Client/ParasClient.h of this tree.
CLIENT_LIB_TARGET := $(BUILD_DIR)/libParasClient.a
$(CLIENT_LIB_TARGET): $(CLIENT_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	@rm -f $@
	$(AR) rcs $@ $^
all: $(CLIENT_LIB_TARGET)
client-lib: $(CLIENT_LIB_TARGET)
.PHONY: client-lib

# paras-keypad-test: two-key steering (MagnetKeyPad logic) replayed from a
# key script against a group PV, through Channel::putFields.
KEYPAD_TEST_TARGET := $(BUILD_DIR)/paras-keypad-test
$(BUILD_DIR)/keypad/paras_keypad_test.o: tools/keypad/paras_keypad_test.cpp Client/ParasClient.h | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -IClient -c $< -o $@
$(KEYPAD_TEST_TARGET): $(BUILD_DIR)/keypad/paras_keypad_test.o $(CLIENT_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
all: $(KEYPAD_TEST_TARGET)
keypad-test: $(KEYPAD_TEST_TARGET)
# Two-key steering end to end: device simulator, stream IOC, group PV, keypad.
test-keypad-steering: $(KEYPAD_TEST_TARGET) $(BUILD_DIR)/paras-device-sim $(CAPVASERVER_TARGET) $(CLIENT_TOOLS_TARGET) $(PARAS_GENERATED_DBD)
	python3 Demo/KeypadSteering/keypad_steering_test.py $(BUILD_DIR)
.PHONY: keypad-test test-keypad-steering
test-client-tools: $(CLIENT_TOOLS_TARGET) $(CAPVASERVER_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/client_tools_test.py $(BUILD_DIR) ./$(CAPVASERVER_TARGET) $(PARAS_GENERATED_DBD)
# Every record type, DTYP and supported field group (tests/db/paras_full_check.db).
# CA+PVA image: CAPVAServerDemo, every check. CA-only image: CAServerDemo; the
# IOC skips the PVA-only records and the PVA checks are reported as skipped.
ifeq ($(call paras_on,PARAS_PROTO_PVA),y)
test-full-db: $(CLIENT_TOOLS_TARGET) $(CAPVASERVER_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/paras_full_check.py $(BUILD_DIR)
else
test-full-db: $(CLIENT_TOOLS_TARGET) $(CASERVER_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/paras_full_check.py $(BUILD_DIR) --ca-only
endif
# Two IOCs with the same ports: the second serves on free TCP ports.
test-port-fallback: $(CLIENT_TOOLS_TARGET) $(CAPVASERVER_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/port_fallback_test.py $(BUILD_DIR) ./$(CAPVASERVER_TARGET) $(PARAS_GENERATED_DBD)
else
client-tools test-client-tools test-full-db test-port-fallback:
	@echo "$@: not built (needs OS=LINUX, PARAS_CLIENT=y and PARAS_CLIENT_TOOLS=y; see make menuconfig)"
endif
.PHONY: client-tools test-client-tools test-full-db test-port-fallback
CLIENT_CA_TEST_TARGET := $(BUILD_DIR)/ClientCATest
$(BUILD_DIR)/tests/ClientCATest.o: tests/ClientCATest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -IClient -c $< -o $@
$(BUILD_DIR)/Client/%.o: Client/%.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -IClient -c $< -o $@
$(CLIENT_CA_TEST_TARGET): $(BUILD_DIR)/tests/ClientCATest.o $(CLIENT_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-client-ca: $(CLIENT_CA_TEST_TARGET) $(CASERVER_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/client_ca_test.py ./$(CLIENT_CA_TEST_TARGET) ./$(CASERVER_TARGET) $(PARAS_GENERATED_DBD)
.PHONY: test-client-ca

# PARAS Channel Access client against a scripted misbehaving server (in-process).
CLIENT_CA_HOSTILE_TEST_TARGET := $(BUILD_DIR)/ClientCAHostileTest
$(BUILD_DIR)/tests/ClientCAHostileTest.o: tests/ClientCAHostileTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -IClient -c $< -o $@
$(CLIENT_CA_HOSTILE_TEST_TARGET): $(BUILD_DIR)/tests/ClientCAHostileTest.o $(CLIENT_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-client-ca-hostile: $(CLIENT_CA_HOSTILE_TEST_TARGET)
	./$(CLIENT_CA_HOSTILE_TEST_TARGET)
.PHONY: test-client-ca-hostile
# The CA server against a misbehaving client (error paths, the IOC keeps serving).
test-ca-server-hostile: $(CASERVER_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/ca_server_hostile_test.py ./$(CASERVER_TARGET) $(PARAS_GENERATED_DBD)
.PHONY: test-ca-server-hostile

# PARAS client core, pvAccess provider, against a running PARAS CA+PVA server.
CLIENT_PVA_TEST_TARGET := $(BUILD_DIR)/ClientPVATest
$(BUILD_DIR)/tests/ClientPVATest.o: tests/ClientPVATest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -IClient -c $< -o $@
$(CLIENT_PVA_TEST_TARGET): $(BUILD_DIR)/tests/ClientPVATest.o $(CLIENT_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-client-pva: $(CLIENT_PVA_TEST_TARGET) $(CAPVASERVER_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/client_pva_test.py ./$(CLIENT_PVA_TEST_TARGET) ./$(CAPVASERVER_TARGET) $(PARAS_GENERATED_DBD)
.PHONY: test-client-pva

# PARAS pvAccess client against a scripted misbehaving server (in-process).
CLIENT_PVA_HOSTILE_TEST_TARGET := $(BUILD_DIR)/ClientPVAHostileTest
$(BUILD_DIR)/tests/ClientPVAHostileTest.o: tests/ClientPVAHostileTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -IClient -c $< -o $@
$(CLIENT_PVA_HOSTILE_TEST_TARGET): $(BUILD_DIR)/tests/ClientPVAHostileTest.o $(CLIENT_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-client-pva-hostile: $(CLIENT_PVA_HOSTILE_TEST_TARGET)
	./$(CLIENT_PVA_HOSTILE_TEST_TARGET)
.PHONY: test-client-pva-hostile

CLIENT_API_MCDC_TEST_TARGET := $(BUILD_DIR)/ClientApiMcdcTest
$(BUILD_DIR)/tests/ClientApiMcdcTest.o: tests/ClientApiMcdcTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -IClient -c $< -o $@
$(CLIENT_API_MCDC_TEST_TARGET): $(BUILD_DIR)/tests/ClientApiMcdcTest.o $(CLIENT_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-client-api-mcdc: $(CLIENT_API_MCDC_TEST_TARGET)
	./$(CLIENT_API_MCDC_TEST_TARGET)
.PHONY: test-client-api-mcdc

# Monitor-queue tests over the wire (the data archiver itself is its own
# project, paras-archiver; docs/APPS.md). WaveformLoadGenerator writes
# waveforms at a fixed rate; MonitorOverrunProbe checks the overrun bits.
MONITOR_TEST_INCLUDES := -IClient -IIOC
LOAD_GENERATOR_TARGET := $(BUILD_DIR)/WaveformLoadGenerator
$(BUILD_DIR)/tests/monitor/WaveformLoadGenerator.o: tests/WaveformLoadGenerator.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(MONITOR_TEST_INCLUDES) -c $< -o $@
$(LOAD_GENERATOR_TARGET): $(BUILD_DIR)/tests/monitor/WaveformLoadGenerator.o $(CLIENT_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
# Monitor queue over the wire: overrun bits mark exactly the events after a
# merged update (default queue and queue of 32), none when the client keeps up.
OVERRUN_PROBE_TARGET := $(BUILD_DIR)/MonitorOverrunProbe
$(BUILD_DIR)/tests/monitor/MonitorOverrunProbe.o: tests/MonitorOverrunProbe.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(MONITOR_TEST_INCLUDES) -c $< -o $@
$(OVERRUN_PROBE_TARGET): $(BUILD_DIR)/tests/monitor/MonitorOverrunProbe.o $(CLIENT_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-monitor-overrun: $(OVERRUN_PROBE_TARGET) $(LOAD_GENERATOR_TARGET) $(CAPVASERVER_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/monitor_overrun_test.py $(BUILD_DIR) $(PARAS_GENERATED_DBD)
.PHONY: test-monitor-overrun

# Channel Access wire layer and DBR codec (host-only unit tests).
CA_WIRE_TEST_TARGET := $(BUILD_DIR)/CAWireTest
CA_DBR_TEST_TARGET  := $(BUILD_DIR)/CADbrTest
$(BUILD_DIR)/tests/CAWireTest.o: tests/CAWireTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(BUILD_DIR)/tests/CADbrTest.o: tests/CADbrTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(CA_WIRE_TEST_TARGET): $(BUILD_DIR)/tests/CAWireTest.o $(BUILD_DIR)/CA/CAWire.o
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
$(CA_DBR_TEST_TARGET): $(BUILD_DIR)/tests/CADbrTest.o $(BUILD_DIR)/CA/CADbr.o $(BUILD_DIR)/CA/CAWire.o
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-ca-wire: $(CA_WIRE_TEST_TARGET)
	./$(CA_WIRE_TEST_TARGET)
test-ca-dbr: $(CA_DBR_TEST_TARGET)
	./$(CA_DBR_TEST_TARGET)
# Channel Access end to end: CAServerDemo on tests/db/ca_e2e.db, driven over
# loopback by tools/ca_client.py; DBR_CTRL values checked against EPICS 7.
test-ca-e2e: $(CASERVER_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/ca_e2e_test.py ./$(CASERVER_TARGET) $(PARAS_GENERATED_DBD)
# Every CA field channel of tests/db/paras_full_check.db: served or not as EPICS,
# reads in all 39 DBR types, good and hostile writes.
test-ca-field-sweep: $(CASERVER_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/ca_field_sweep_test.py ./$(CASERVER_TARGET) $(PARAS_GENERATED_DBD)
# Both protocols in one IOC: CA and PVA clients see each other's puts and the
# scanner's updates; the CA end-to-end checks run against the combined IOC.
test-capva-e2e: $(CAPVASERVER_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/capva_e2e_test.py ./$(CAPVASERVER_TARGET) $(PARAS_GENERATED_DBD)
# The pvAccess server against a misbehaving client (error paths, the IOC keeps serving).
test-pva-server-hostile: $(CAPVASERVER_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/pva_server_hostile_test.py ./$(CAPVASERVER_TARGET) $(PARAS_GENERATED_DBD)
.PHONY: test-pva-server-hostile
.PHONY: test-ca-field-sweep test-ca-wire test-ca-dbr test-ca-e2e test-capva-e2e


# OSAL timer-event behavior (Linux timing backend).
TIMER_TEST_TARGET := $(BUILD_DIR)/OSALTimerEventTest
TIMER_TEST_OBJECT := $(BUILD_DIR)/tests/OSALTimerEventTest.o
$(TIMER_TEST_OBJECT): tests/OSALTimerEventTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) -I. -IPVA -IOSAL $(OS_INCLUDES) $(OS_DEFINES) $(CXXFLAGS) -c $< -o $@
$(TIMER_TEST_TARGET): $(TIMER_TEST_OBJECT) $(BUILD_DIR)/OSAL/Linux/OSALTimerEventLinux.o
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-timer: $(TIMER_TEST_TARGET)
	./$(TIMER_TEST_TARGET)
.PHONY: test-timer


# OSAL TCP receive with a millisecond timeout and the monotonic clock
# (used by StreamDevice ports): data / 0 on timeout / -1 when closed.
RECEIVEFOR_TEST_TARGET := $(BUILD_DIR)/OSALSocketReceiveForTest
$(BUILD_DIR)/tests/OSALSocketReceiveForTest.o: tests/OSALSocketReceiveForTest.cpp OSAL/OSALSocket.h OSAL/OSALTime.h | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) -I. -IPVA -IOSAL $(OS_INCLUDES) $(OS_DEFINES) $(CXXFLAGS) -c $< -o $@
$(RECEIVEFOR_TEST_TARGET): $(BUILD_DIR)/tests/OSALSocketReceiveForTest.o $(OSAL_CPP_OBJECTS) $(BUILD_DIR)/OSAL/PVALogGlobals.o
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
ifeq ($(OS),LINUX)
test-osal-receive: $(RECEIVEFOR_TEST_TARGET)
	./$(RECEIVEFOR_TEST_TARGET)
test: test-osal-receive
endif
.PHONY: test-osal-receive

# OSAL work queue (portable, built from OSAL task/event/mutex): bounded
# capacity, wake-up, draining on shutdown, join.
WORKQUEUE_TEST_TARGET := $(BUILD_DIR)/OSALWorkQueueTest
$(BUILD_DIR)/tests/OSALWorkQueueTest.o: tests/OSALWorkQueueTest.cpp OSAL/OSALWorkQueue.h | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) -I. -IPVA -IOSAL $(OS_INCLUDES) $(OS_DEFINES) $(CXXFLAGS) -c $< -o $@
$(WORKQUEUE_TEST_TARGET): $(BUILD_DIR)/tests/OSALWorkQueueTest.o $(OSAL_CPP_OBJECTS) $(BUILD_DIR)/OSAL/PVALogGlobals.o $(BUILD_DIR)/OSAL/OSALWorkQueue.o
	$(CXX) $(LDFLAGS) -o $@ $(sort $^) $(LDLIBS)
ifeq ($(OS),LINUX)
test-osal-workqueue: $(WORKQUEUE_TEST_TARGET)
	./$(WORKQUEUE_TEST_TARGET)
test: test-osal-workqueue
endif
.PHONY: test-osal-workqueue

# Zephyr OSAL backend on the host (no Zephyr toolchain needed): OSAL/Zephyr
# built against the pthread kernel shim in tools/zephyr_host_shim, running
# the Zephyr-specific test and the portable OSAL tests (timer event, work
# queue, receiveFor). Checks the backend's own logic; Zephyr itself is
# checked by running the image (OSAL/Zephyr/README_ZEPHYR.md).
ZSHIM_DIR := $(BUILD_DIR)/zephyr-shim
ZSHIM_CXXFLAGS := -std=c++11 -O1 -g -Wall -pthread \
    -I. -IPVA -IOSAL -IOSAL/Zephyr -Itools/zephyr_host_shim -I$(PARAS_GENERATED_DIR) \
    -DOSAL_TARGET_OS=OSAL_OS_ZEPHYR -DPARAS_OS_ZEPHYR
ZSHIM_LIB_SOURCES := \
    OSAL/Zephyr/OSALSocketZephyr.cpp OSAL/Zephyr/OSALTaskZephyr.cpp \
    OSAL/Zephyr/OSALMutexZephyr.cpp OSAL/Zephyr/OSALTimerEventZephyr.cpp \
    OSAL/Zephyr/OSALEventZephyr.cpp OSAL/Zephyr/OSALTimeZephyr.cpp \
    OSAL/PVALogGlobals.cpp OSAL/OSALWorkQueue.cpp \
    tools/zephyr_host_shim/zephyr_host_shim.cpp
ZSHIM_LIB_OBJECTS := $(ZSHIM_LIB_SOURCES:%.cpp=$(ZSHIM_DIR)/%.o)
ZSHIM_TESTS := OSALZephyrBackendTest OSALTimerEventTest OSALWorkQueueTest OSALSocketReceiveForTest
ZSHIM_TEST_TARGETS := $(ZSHIM_TESTS:%=$(ZSHIM_DIR)/%)

$(ZSHIM_DIR)/%.o: %.cpp $(wildcard OSAL/Zephyr/*.h) tools/zephyr_host_shim/zephyr/kernel.h | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(ZSHIM_CXXFLAGS) -c $< -o $@
$(ZSHIM_DIR)/%: $(ZSHIM_DIR)/tests/%.o $(ZSHIM_LIB_OBJECTS)
	$(CXX) -pthread -o $@ $^
ifeq ($(OS),LINUX)
test-zephyr-osal: $(ZSHIM_TEST_TARGETS)
	@set -e; for t in $(ZSHIM_TEST_TARGETS); do echo "== $$t (Zephyr OSAL, host shim)"; ./$$t; done
test: test-zephyr-osal
endif
.PHONY: test-zephyr-osal
.SECONDARY: $(ZSHIM_LIB_OBJECTS) $(ZSHIM_TESTS:%=$(ZSHIM_DIR)/tests/%.o)

# Portable scanner scheduling test (Linux host test).
SCANNER_TEST_TARGET := $(BUILD_DIR)/ScannerServiceTest
SCANNER_TEST_OBJECT := $(BUILD_DIR)/tests/ScannerServiceTest.o
$(SCANNER_TEST_OBJECT): tests/ScannerServiceTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) -I. -IPVA -IOSAL $(OS_INCLUDES) $(OS_DEFINES) $(CXXFLAGS) -c $< -o $@
$(SCANNER_TEST_TARGET): $(SCANNER_TEST_OBJECT) $(BUILD_DIR)/Scanner/ScannerService.o $(OSAL_CPP_OBJECTS) $(BUILD_DIR)/OSAL/PVALogGlobals.o
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-scanner: $(SCANNER_TEST_TARGET)
	./$(SCANNER_TEST_TARGET)
.PHONY: test-scanner


# IOC shell core: portable parser/registry/dispatcher tested without OS console.
IOCSHELL_TEST_TARGET := $(BUILD_DIR)/IOCShellTest
IOCSHELL_TEST_OBJECT := $(BUILD_DIR)/tests/IOCShellTest.o
IOCSHELL_OBJECTS := \
    $(BUILD_DIR)/Shell/CommandParser.o \
    $(BUILD_DIR)/Shell/CommandRegistry.o \
    $(BUILD_DIR)/Shell/IOCShell.o
$(IOCSHELL_TEST_OBJECT): tests/IOCShellTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) -I. $(OS_INCLUDES) $(OS_DEFINES) $(CXXFLAGS) -c $< -o $@
$(IOCSHELL_TEST_TARGET): $(IOCSHELL_TEST_OBJECT) $(IOCSHELL_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-iocshell: $(IOCSHELL_TEST_TARGET)
	./$(IOCSHELL_TEST_TARGET)
.PHONY: test-iocshell
# listRPC in the IOC this configuration builds (PVA: services listed; CA only: reported).
ifeq ($(call paras_on,PARAS_PROTO_PVA),y)
test-shell-listrpc: $(PVASERVER_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/shell_listrpc_test.py ./$(PVASERVER_TARGET) $(PARAS_GENERATED_DBD)
else
test-shell-listrpc: $(CASERVER_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/shell_listrpc_test.py ./$(CASERVER_TARGET) $(PARAS_GENERATED_DBD) --ca-only
endif
.PHONY: test-shell-listrpc

# ---- Modbus TCP (docs/MODBUS.md) ----------------------------------------------------
# paras-modbus-server: a Modbus TCP server / device simulator (Linux host tool,
# built whatever the device options). ModbusProtocolTest: frames, data types,
# word orders, link parsing, the server's answers. test-modbus: the "Modbus TCP"
# device support of this IOC against paras-modbus-server (every record type,
# I/O Intr, writes, readback, exceptions, lost and restored connection).
MODBUS_SERVER_TARGET := $(BUILD_DIR)/paras-modbus-server
MODBUS_PROTOCOL_TEST_TARGET := $(BUILD_DIR)/ModbusProtocolTest
MODBUS_TOOL_OBJ := $(BUILD_DIR)/modbus-tool/ModbusProtocol.o
MODBUS_ANY_DEVICE := $(strip $(foreach o,$(filter %_MODBUS,$(PARAS_DEVICE_OPTIONS)),$(call paras_on,$(o))))
$(MODBUS_TOOL_OBJ): DeviceSupport/ModbusProtocol.cpp DeviceSupport/ModbusProtocol.h
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -IDeviceSupport -c $< -o $@
$(BUILD_DIR)/modbus-tool/paras_modbus_server.o: tools/modbus/paras_modbus_server.cpp DeviceSupport/ModbusProtocol.h
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -IDeviceSupport -c $< -o $@
$(MODBUS_SERVER_TARGET): $(BUILD_DIR)/modbus-tool/paras_modbus_server.o $(MODBUS_TOOL_OBJ)
	$(CXX) $(LDFLAGS) -o $@ $^ -pthread $(LDLIBS)
$(BUILD_DIR)/modbus-tool/ModbusProtocolTest.o: tests/ModbusProtocolTest.cpp DeviceSupport/ModbusProtocol.h
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -IDeviceSupport -c $< -o $@
$(MODBUS_PROTOCOL_TEST_TARGET): $(BUILD_DIR)/modbus-tool/ModbusProtocolTest.o $(MODBUS_TOOL_OBJ)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
ifeq ($(OS),LINUX)
all: $(MODBUS_SERVER_TARGET)
modbus-server: $(MODBUS_SERVER_TARGET)
test-modbus-protocol: $(MODBUS_PROTOCOL_TEST_TARGET)
	./$(MODBUS_PROTOCOL_TEST_TARGET)
test: test-modbus-protocol
ifneq ($(and $(MODBUS_ANY_DEVICE),$(CLIENT_TOOLS_ENABLED)),)
MODBUS_TEST_IOC := $(if $(call paras_on,PARAS_PROTO_PVA),$(if $(call paras_on,PARAS_PROTO_CA),$(CAPVASERVER_TARGET),$(PVASERVER_TARGET)),$(CASERVER_TARGET))
test-modbus: $(MODBUS_SERVER_TARGET) $(MODBUS_TEST_IOC) $(CLIENT_TOOLS_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/modbus_test.py $(BUILD_DIR) ./$(MODBUS_TEST_IOC) $(PARAS_GENERATED_DBD) $(if $(call paras_on,PARAS_PROTO_PVA),pva,ca)
test: test-modbus
else
test: test-modbus-skipped
test-modbus-skipped:
	@echo "SKIPPED: test-modbus(needs-a-Modbus-device-option-and-the-client-tools)"
.PHONY: test-modbus-skipped
endif
endif
.PHONY: modbus-server test-modbus-protocol test-modbus


# ---- LLRF controller tutorial (Demo/LLRFController/README.md) ---------------------
# test-llrf: the shipped llrf_controller.db against the in-process simulator.
LLRF_ANY_DEVICE := $(strip $(foreach o,$(filter %_LLRF,$(PARAS_DEVICE_OPTIONS)),$(call paras_on,$(o))))
ifeq ($(OS),LINUX)
ifneq ($(and $(LLRF_ANY_DEVICE),$(CLIENT_TOOLS_ENABLED)),)
LLRF_TEST_IOC := $(if $(call paras_on,PARAS_PROTO_PVA),$(if $(call paras_on,PARAS_PROTO_CA),$(CAPVASERVER_TARGET),$(PVASERVER_TARGET)),$(CASERVER_TARGET))
test-llrf: $(LLRF_TEST_IOC) $(CLIENT_TOOLS_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/llrf_test.py $(BUILD_DIR) ./$(LLRF_TEST_IOC) $(PARAS_GENERATED_DBD) $(if $(call paras_on,PARAS_PROTO_PVA),pva,ca)
test: test-llrf
else
test: test-llrf-skipped
test-llrf-skipped:
	@echo "SKIPPED: test-llrf(needs-an-LLRF-device-option-and-the-client-tools)"
.PHONY: test-llrf-skipped
endif
endif
.PHONY: test-llrf

# ---- StreamDevice protocols (docs/STREAM.md) ----------------------------------------
# paras-danfysik-sim: a Danfysik System 8000 power supply simulator (Linux host
# tool). StreamProtocolTest: .proto parsing, formats, checksums, matching.
# test-stream: the "stream" device support against the simulator (every record
# type, I/O Intr, @init, timeouts, mismatches, interlocks, reconnect).
DANFYSIK_SIM_TARGET := $(BUILD_DIR)/paras-danfysik-sim
STREAM_PROTOCOL_TEST_TARGET := $(BUILD_DIR)/StreamProtocolTest
STREAM_TOOL_SOURCES := StreamParse StreamProtocol StreamFormat StreamChecksum
STREAM_TOOL_OBJ := $(addprefix $(BUILD_DIR)/stream-tool/,$(addsuffix .o,$(STREAM_TOOL_SOURCES)))
STREAM_ANY_DEVICE := $(strip $(foreach o,$(filter %_STREAM,$(PARAS_DEVICE_OPTIONS)),$(call paras_on,$(o))))
$(BUILD_DIR)/stream-tool/Stream%.o: DeviceSupport/Stream%.cpp DeviceSupport/StreamProtocol.h DeviceSupport/StreamParse.h
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -IDeviceSupport -c $< -o $@
$(BUILD_DIR)/stream-tool/paras_danfysik_sim.o: tools/stream/paras_danfysik_sim.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@
$(DANFYSIK_SIM_TARGET): $(BUILD_DIR)/stream-tool/paras_danfysik_sim.o
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
# paras-device-sim: the site instruments (SYS9100.proto, steerer.proto,
# fc.proto, beam.proto), one TCP port per device (Linux host tool).
DEVICE_SIM_TARGET := $(BUILD_DIR)/paras-device-sim
$(BUILD_DIR)/stream-tool/paras_device_sim.o: tools/stream/paras_device_sim.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@
$(DEVICE_SIM_TARGET): $(BUILD_DIR)/stream-tool/paras_device_sim.o
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
$(BUILD_DIR)/stream-tool/StreamProtocolTest.o: tests/StreamProtocolTest.cpp DeviceSupport/StreamProtocol.h
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -IDeviceSupport -c $< -o $@
$(STREAM_PROTOCOL_TEST_TARGET): $(BUILD_DIR)/stream-tool/StreamProtocolTest.o $(STREAM_TOOL_OBJ)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
ifeq ($(OS),LINUX)
all: $(DANFYSIK_SIM_TARGET) $(DEVICE_SIM_TARGET)
danfysik-sim: $(DANFYSIK_SIM_TARGET)
device-sim: $(DEVICE_SIM_TARGET)
test-stream-protocol: $(STREAM_PROTOCOL_TEST_TARGET)
	./$(STREAM_PROTOCOL_TEST_TARGET)
test: test-stream-protocol
ifneq ($(and $(STREAM_ANY_DEVICE),$(CLIENT_TOOLS_ENABLED)),)
STREAM_TEST_IOC := $(if $(call paras_on,PARAS_PROTO_PVA),$(if $(call paras_on,PARAS_PROTO_CA),$(CAPVASERVER_TARGET),$(PVASERVER_TARGET)),$(CASERVER_TARGET))
test-stream: $(DANFYSIK_SIM_TARGET) $(STREAM_TEST_IOC) $(CLIENT_TOOLS_TARGET) $(PARAS_GENERATED_DBD)
	python3 tests/stream_test.py $(BUILD_DIR) ./$(STREAM_TEST_IOC) $(PARAS_GENERATED_DBD) $(if $(call paras_on,PARAS_PROTO_PVA),pva,ca)
test: test-stream
else
test: test-stream-skipped
test-stream-skipped:
	@echo "SKIPPED: test-stream(needs-a-stream-device-option-and-the-client-tools)"
.PHONY: test-stream-skipped
endif
endif
.PHONY: danfysik-sim device-sim test-stream-protocol test-stream


# PVA request-handler integration test: channel creation + GET init/value.
PVA_INTEGRATION_TEST_TARGET := $(BUILD_DIR)/PVARequestIntegrationTest
PVA_INTEGRATION_TEST_OBJECT := $(BUILD_DIR)/tests/PVARequestIntegrationTest.o
$(PVA_INTEGRATION_TEST_OBJECT): tests/PVARequestIntegrationTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) -I. -IPVA -IOSAL $(OS_INCLUDES) $(OS_DEFINES) $(CXXFLAGS) -c $< -o $@
$(PVA_INTEGRATION_TEST_TARGET): $(PVA_INTEGRATION_TEST_OBJECT) $(PVA_CPP_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-pva-integration: $(PVA_INTEGRATION_TEST_TARGET)
	./$(PVA_INTEGRATION_TEST_TARGET)
.PHONY: test-pva-integration

# Real loopback UDP discovery integration test (Linux host).
ifeq ($(OS),LINUX)
UDP_INTEGRATION_TEST_TARGET := $(BUILD_DIR)/PVAUdpDiscoveryIntegrationTest
UDP_INTEGRATION_TEST_OBJECT := $(BUILD_DIR)/tests/PVAUdpDiscoveryIntegrationTest.o
$(UDP_INTEGRATION_TEST_OBJECT): tests/PVAUdpDiscoveryIntegrationTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) -I. -IPVA -IOSAL $(OS_INCLUDES) $(OS_DEFINES) $(CXXFLAGS) -c $< -o $@
$(UDP_INTEGRATION_TEST_TARGET): $(UDP_INTEGRATION_TEST_OBJECT) $(PVA_CPP_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-pva-udp-integration: $(UDP_INTEGRATION_TEST_TARGET)
	./$(UDP_INTEGRATION_TEST_TARGET)
TEST_UDP_DEP := test-pva-udp-integration
.PHONY: test-pva-udp-integration
else
TEST_UDP_DEP :=
endif
test: $(if $(call paras_on,PARAS_PROTO_PVA),$(TEST_UDP_DEP))

# Real loopback TCP integration test for the Linux PVA listener and handshake.
ifeq ($(OS),LINUX)
TCP_INTEGRATION_TEST_TARGET := $(BUILD_DIR)/PVATcpSocketIntegrationTest
TCP_INTEGRATION_TEST_OBJECT := $(BUILD_DIR)/tests/PVATcpSocketIntegrationTest.o
$(TCP_INTEGRATION_TEST_OBJECT): tests/PVATcpSocketIntegrationTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) -I. -IPVA -IOSAL $(OS_INCLUDES) $(OS_DEFINES) $(CXXFLAGS) -c $< -o $@
$(TCP_INTEGRATION_TEST_TARGET): $(TCP_INTEGRATION_TEST_OBJECT) $(PVA_CPP_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-pva-tcp-integration: $(TCP_INTEGRATION_TEST_TARGET)
	./$(TCP_INTEGRATION_TEST_TARGET)
TEST_TCP_DEP := test-pva-tcp-integration
.PHONY: test-pva-tcp-integration
else
TEST_TCP_DEP :=
endif
test: $(if $(call paras_on,PARAS_PROTO_PVA),$(TEST_TCP_DEP))

# Reproducible Linux-host coverage run. Requires GCC/gcov and Python 3.
#
#   make OS=LINUX coverage                      report in coverage/index.html
#   make OS=LINUX coverage COVERAGE_MIN_LINE=0  report only, no gate
#
# MC/DC (condition coverage) needs GCC 14 or later:
#
#   make OS=LINUX coverage MCDC=1 CC=gcc-14 CXX=g++-14 GCOV=gcov-14
#
# MCDC=1 adds -fcondition-coverage and asks gcov for condition data; the report
# then gains a Conditions column, per-line MC/DC annotations and a list of
# expressions whose terms were never shown to independently decide the outcome.
# COVERAGE_MIN_CONDITION gates it like the line and branch minimums.
#
# The test log is kept in coverage/test.log and the number of passing tests
# comes from it. COVERAGE_MIN_LINE / COVERAGE_MIN_BRANCH (percent) fail the
# target when coverage drops below them; set just under the measured values
# so a change that removes tests, or adds untested code, is noticed.
COVERAGE_DIR           ?= coverage
COVERAGE_MIN_LINE      ?= 83
COVERAGE_MIN_BRANCH    ?= 66
COVERAGE_MIN_CONDITION ?= 0
MCDC                   ?= 0
GCOV                   ?= gcov
COVERAGE_FLAGS         := -O0 -g --coverage -fprofile-update=atomic -fPIC \
                          $(if $(filter 1,$(MCDC)),-fcondition-coverage)
COVERAGE_GCOV_ARGS     := --gcov $(GCOV) $(if $(filter 1,$(MCDC)),--conditions)
coverage:
	$(MAKE) clean OS=LINUX
	rm -rf $(COVERAGE_DIR) && mkdir -p $(COVERAGE_DIR)
	$(MAKE) OS=LINUX CXXFLAGS='$(COVERAGE_FLAGS) -std=c++11 -MMD -MP' CFLAGS='$(COVERAGE_FLAGS) -MMD -MP' LDFLAGS='-pthread --coverage' LDLIBS='-pthread --coverage $(SPVA_LDLIBS)' test > $(COVERAGE_DIR)/test.log 2>&1; \
	    status=$$?; cat $(COVERAGE_DIR)/test.log; \
	    if [ $$status -ne 0 ]; then echo "coverage: test run failed (exit $$status)"; exit $$status; fi
	python3 tools/generate_coverage.py --build-dir build/LINUX --output-dir $(COVERAGE_DIR) \
	    --test-log $(COVERAGE_DIR)/test.log $(COVERAGE_GCOV_ARGS) \
	    --fail-under-line $(COVERAGE_MIN_LINE) --fail-under-branch $(COVERAGE_MIN_BRANCH) \
	    --fail-under-condition $(COVERAGE_MIN_CONDITION)
.PHONY: coverage

# MC/DC with Clang/LLVM 18+ (no GCC 14 needed):
#
#   make OS=LINUX coverage-mcdc                 report in coverage-mcdc/index.html
#
# Source-based coverage: -fprofile-instr-generate -fcoverage-mapping
# -fcoverage-mcdc. Every test binary and IOC started by the tests writes a
# .profraw file; they are merged with llvm-profdata and exported with llvm-cov
# (lcov for lines/branches/functions, JSON for the MC/DC decision records).
# MC/DC is unique-cause: a condition counts as covered when the tests ran an
# independence pair for it. Clang 18 instruments decisions of up to six
# conditions (larger ones are reported as branches only, with a warning).
# When compiler-rt's profile runtime is not installed (Ubuntu:
# libclang-rt-18-dev), tools/llvmprof/paras_profile_rt.c is linked instead.
LLVM_SUFFIX            ?= -18
COVERAGE_MCDC_DIR      ?= coverage-mcdc
CLANG_PROFILE_RT       := $(shell clang$(LLVM_SUFFIX) -print-file-name=libclang_rt.profile-x86_64.a 2>/dev/null)
COVERAGE_MCDC_FLAGS    := -O0 -g -fprofile-instr-generate -fcoverage-mapping -fcoverage-mcdc -mllvm -disable-vp=true
# COVERAGE_MCDC_RUNTIME=builtin forces tools/llvmprof/paras_profile_rt.c.
# compiler-rt's runtime writes the profile only when __llvm_profile_runtime is
# referenced (the clang driver adds it when it links); the link below asks for
# it with -Wl,-u, because it does not link through -fprofile-instr-generate.
COVERAGE_MCDC_RUNTIME  ?= auto
COVERAGE_MCDC_RT       := $(if $(and $(filter auto,$(COVERAGE_MCDC_RUNTIME)),$(wildcard $(CLANG_PROFILE_RT))),$(CLANG_PROFILE_RT),$(CURDIR)/$(COVERAGE_MCDC_DIR)/paras_profile_rt.o)
coverage-mcdc:
	$(MAKE) clean OS=LINUX
	rm -rf $(COVERAGE_MCDC_DIR) && mkdir -p $(COVERAGE_MCDC_DIR)/prof
	clang$(LLVM_SUFFIX) -O1 -c tools/llvmprof/paras_profile_rt.c -o $(COVERAGE_MCDC_DIR)/paras_profile_rt.o
	LLVM_PROFILE_FILE=$(CURDIR)/$(COVERAGE_MCDC_DIR)/prof/%p.profraw \
	$(MAKE) OS=LINUX CC=clang$(LLVM_SUFFIX) CXX=clang++$(LLVM_SUFFIX) \
	    CXXFLAGS='$(COVERAGE_MCDC_FLAGS) -std=c++11 -MMD -MP' CFLAGS='$(COVERAGE_MCDC_FLAGS) -MMD -MP' \
	    LDFLAGS='-pthread -Wl,-u,__llvm_profile_runtime' LDLIBS='-pthread $(COVERAGE_MCDC_RT)' test > $(COVERAGE_MCDC_DIR)/test.log 2>&1; \
	    status=$$?; cat $(COVERAGE_MCDC_DIR)/test.log; \
	    if [ $$status -ne 0 ]; then echo "coverage-mcdc: test run failed (exit $$status)"; exit $$status; fi
	@ls $(COVERAGE_MCDC_DIR)/prof/*.profraw >/dev/null 2>&1 || { \
	    echo "coverage-mcdc: the tests passed but no program wrote a profile (.profraw)."; \
	    echo "  profile runtime used: $(COVERAGE_MCDC_RT)"; \
	    echo "  try the built-in one: make OS=LINUX coverage-mcdc COVERAGE_MCDC_RUNTIME=builtin"; exit 1; }
	@echo "coverage-mcdc: $$(ls $(COVERAGE_MCDC_DIR)/prof/*.profraw | wc -l) profiles, runtime $(COVERAGE_MCDC_RT)"
	llvm-profdata$(LLVM_SUFFIX) merge -sparse -o $(COVERAGE_MCDC_DIR)/paras.profdata $(COVERAGE_MCDC_DIR)/prof/*.profraw
	objs=$$(for f in $$(find build/LINUX -maxdepth 1 -type f -perm -u+x); do \
	    llvm-cov$(LLVM_SUFFIX) report $$f -instr-profile=$(COVERAGE_MCDC_DIR)/paras.profdata >/dev/null 2>&1 && echo "-object $$f"; done); \
	    first=$$(echo $$objs | awk '{print $$2}'); rest=$$(echo $$objs | cut -d' ' -f3-); \
	    llvm-cov$(LLVM_SUFFIX) export -format=lcov -instr-profile=$(COVERAGE_MCDC_DIR)/paras.profdata $$first $$rest > $(COVERAGE_MCDC_DIR)/llvm.lcov && \
	    llvm-cov$(LLVM_SUFFIX) export -instr-profile=$(COVERAGE_MCDC_DIR)/paras.profdata $$first $$rest > $(COVERAGE_MCDC_DIR)/llvm.json
	python3 tools/generate_coverage.py --output-dir $(COVERAGE_MCDC_DIR) --test-log $(COVERAGE_MCDC_DIR)/test.log \
	    --llvm-lcov $(COVERAGE_MCDC_DIR)/llvm.lcov --llvm-json $(COVERAGE_MCDC_DIR)/llvm.json \
	    --fail-under-condition $(COVERAGE_MIN_CONDITION)
.PHONY: coverage-mcdc


# Monitor registry lifecycle regression: START idempotence, STOP/DESTROY removal,
# same-PV subscriptions on separate connections, and disconnect cleanup.
MONITOR_REGISTRY_TEST_TARGET := $(BUILD_DIR)/MonitorRegistryTest
MONITOR_REGISTRY_TEST_OBJECT := $(BUILD_DIR)/tests/MonitorRegistryTest.o
$(MONITOR_REGISTRY_TEST_OBJECT): tests/MonitorRegistryTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(MONITOR_REGISTRY_TEST_TARGET): $(MONITOR_REGISTRY_TEST_OBJECT) $(PVA_CPP_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-monitor-registry: $(MONITOR_REGISTRY_TEST_TARGET)
	./$(MONITOR_REGISTRY_TEST_TARGET)
.PHONY: test-monitor-registry

# Monitor delivery regression: a stalled client cannot block the publisher or
# other clients, a failed send stops the stream, and stale updates are dropped.
MONITOR_DELIVERY_TEST_TARGET := $(BUILD_DIR)/MonitorDeliveryTest
MONITOR_DELIVERY_TEST_OBJECT := $(BUILD_DIR)/tests/MonitorDeliveryTest.o
$(MONITOR_DELIVERY_TEST_OBJECT): tests/MonitorDeliveryTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(MONITOR_DELIVERY_TEST_TARGET): $(MONITOR_DELIVERY_TEST_OBJECT) $(PVA_CPP_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-monitor-delivery: $(MONITOR_DELIVERY_TEST_TARGET)
	./$(MONITOR_DELIVERY_TEST_TARGET)
.PHONY: test-monitor-delivery

# Monitor queue: pvRequest record[queueSize=N] per monitor, overrun bits.
MONITOR_QUEUE_TEST_TARGET := $(BUILD_DIR)/MonitorQueueTest
$(BUILD_DIR)/tests/MonitorQueueTest.o: tests/MonitorQueueTest.cpp PVA/MonitorOutbox.h | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(MONITOR_QUEUE_TEST_TARGET): $(BUILD_DIR)/tests/MonitorQueueTest.o $(PVA_CPP_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-monitor-queue: $(MONITOR_QUEUE_TEST_TARGET)
	./$(MONITOR_QUEUE_TEST_TARGET)
.PHONY: test-monitor-queue

# DBD device-support registration regression: distinct implementations per DTYP,
# duplicate/unknown declarations, and all-or-nothing validation.
DEVICE_DBD_TEST_TARGET := $(BUILD_DIR)/DeviceSupportDBDTest
DEVICE_DBD_TEST_OBJECT := $(BUILD_DIR)/tests/DeviceSupportDBDTest.o
$(DEVICE_DBD_TEST_OBJECT): tests/DeviceSupportDBDTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(DEVICE_DBD_TEST_TARGET): $(DEVICE_DBD_TEST_OBJECT) $(PVA_LINK_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS) $(PARASIOC_CORE_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-device-support-dbd: $(DEVICE_DBD_TEST_TARGET)
	./$(DEVICE_DBD_TEST_TARGET)
.PHONY: test-device-support-dbd


# EPICS IOC semantics: init order, forward links, I/O Intr and Event scanning.
EPICS_TEST_TARGET := $(BUILD_DIR)/EpicsSemanticsTest
EPICS_TEST_OBJECT := $(BUILD_DIR)/tests/EpicsSemanticsTest.o
$(EPICS_TEST_OBJECT): tests/EpicsSemanticsTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(EPICS_TEST_TARGET): $(EPICS_TEST_OBJECT) $(PVA_LINK_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS) $(PARASIOC_CORE_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-epics-semantics: $(EPICS_TEST_TARGET)
	./$(EPICS_TEST_TARGET)
.PHONY: test-epics-semantics


# PVA introspection and RPC: GET_FIELD (pvinfo), RPC (pvcall), server channel (pvlist).
RPC_TEST_TARGET := $(BUILD_DIR)/PVAIntrospectionRpcTest
RPC_TEST_OBJECT := $(BUILD_DIR)/tests/PVAIntrospectionRpcTest.o
$(RPC_TEST_OBJECT): tests/PVAIntrospectionRpcTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(RPC_TEST_TARGET): $(RPC_TEST_OBJECT) $(PVA_CPP_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-pva-rpc: $(RPC_TEST_TARGET)
	./$(RPC_TEST_TARGET)
.PHONY: test-pva-rpc


# PUT_GET, ARRAY and big-endian clients.
PUTGET_TEST_TARGET := $(BUILD_DIR)/PVAPutGetArrayTest
PUTGET_TEST_OBJECT := $(BUILD_DIR)/tests/PVAPutGetArrayTest.o
$(PUTGET_TEST_OBJECT): tests/PVAPutGetArrayTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(PUTGET_TEST_TARGET): $(PUTGET_TEST_OBJECT) $(PVA_CPP_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-pva-putget-array: $(PUTGET_TEST_TARGET)
	./$(PUTGET_TEST_TARGET)
.PHONY: test-pva-putget-array


# Monitor changed sets: diff bitset, outbox late-post bits, PUT/PUT_GET publish
# the alarm and timeStamp changes made by record processing.
CHANGEDSET_TEST_TARGET := $(BUILD_DIR)/MonitorChangedSetTest
CHANGEDSET_TEST_OBJECT := $(BUILD_DIR)/tests/MonitorChangedSetTest.o
$(CHANGEDSET_TEST_OBJECT): tests/MonitorChangedSetTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(CHANGEDSET_TEST_TARGET): $(CHANGEDSET_TEST_OBJECT) $(PVA_CPP_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-monitor-changed-set: $(CHANGEDSET_TEST_TARGET)
	./$(CHANGEDSET_TEST_TARGET)
.PHONY: test-monitor-changed-set


# NTNDArray: type, numbering, ndarray record, large frames, client writes, simulation.
NTNDARRAY_TEST_TARGET := $(BUILD_DIR)/NTNDArrayTest
NTNDARRAY_TEST_OBJECT := $(BUILD_DIR)/tests/NTNDArrayTest.o
$(NTNDARRAY_TEST_OBJECT): tests/NTNDArrayTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
# BI/BO record and Soft Channel device-support regression test
BIBO_TEST_TARGET := $(BUILD_DIR)/BiBoRecordSupportTest
BIBO_TEST_OBJECT := $(BUILD_DIR)/tests/BiBoRecordSupportTest.o
$(BIBO_TEST_OBJECT): tests/BiBoRecordSupportTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(BIBO_TEST_TARGET): $(BIBO_TEST_OBJECT) $(PVA_LINK_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS) $(PARASIOC_CORE_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-bibo: $(BIBO_TEST_TARGET)
	./$(BIBO_TEST_TARGET)
.PHONY: test-bibo

VALARM_TEST_TARGET := $(BUILD_DIR)/ValueAlarmTest
VALARM_TEST_OBJECT := $(BUILD_DIR)/tests/ValueAlarmTest.o
$(VALARM_TEST_OBJECT): tests/ValueAlarmTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(VALARM_TEST_TARGET): $(VALARM_TEST_OBJECT) $(PVA_LINK_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS) $(PARASIOC_CORE_OBJECTS) | $(PARAS_GENERATED_DBD)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-value-alarm: $(VALARM_TEST_TARGET)
	./$(VALARM_TEST_TARGET)
.PHONY: test-value-alarm

TIMESTAMP_TEST_TARGET := $(BUILD_DIR)/TimeStampTest
TIMESTAMP_TEST_OBJECT := $(BUILD_DIR)/tests/TimeStampTest.o
$(TIMESTAMP_TEST_OBJECT): tests/TimeStampTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(TIMESTAMP_TEST_TARGET): $(TIMESTAMP_TEST_OBJECT) $(PVA_LINK_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS) $(PARASIOC_CORE_OBJECTS) | $(PARAS_GENERATED_DBD)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-timestamp: $(TIMESTAMP_TEST_TARGET)
	./$(TIMESTAMP_TEST_TARGET)
.PHONY: test-timestamp

IOCDB_TEST_TARGET := $(BUILD_DIR)/IocDatabaseTest
IOCDB_TEST_OBJECT := $(BUILD_DIR)/tests/IocDatabaseTest.o
$(IOCDB_TEST_OBJECT): tests/IocDatabaseTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) -I./Shell $(CXXFLAGS) -c $< -o $@
$(IOCDB_TEST_TARGET): $(IOCDB_TEST_OBJECT) $(PVA_LINK_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS) $(PARASIOC_CORE_OBJECTS) | $(PARAS_GENERATED_DBD)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-iocdb: $(IOCDB_TEST_TARGET)
	./$(IOCDB_TEST_TARGET)
.PHONY: test-iocdb

# MC/DC tests (docs/COVERAGE.md): inputs chosen so that each condition of the
# decisions in the PVA codec and the IOC database semantics has an
# independence pair.
PVAWIRE_MCDC_TEST_TARGET := $(BUILD_DIR)/PVAWireMcdcTest
PVAWIRE_MCDC_TEST_OBJECT := $(BUILD_DIR)/tests/PVAWireMcdcTest.o
$(PVAWIRE_MCDC_TEST_OBJECT): tests/PVAWireMcdcTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) -I. -IPVA -IOSAL $(OS_INCLUDES) $(OS_DEFINES) $(CXXFLAGS) -c $< -o $@
$(PVAWIRE_MCDC_TEST_TARGET): $(PVAWIRE_MCDC_TEST_OBJECT) $(PVA_CPP_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-pvawire-mcdc: $(PVAWIRE_MCDC_TEST_TARGET)
	./$(PVAWIRE_MCDC_TEST_TARGET)
IOCSEM_MCDC_TEST_TARGET := $(BUILD_DIR)/IocSemanticsMcdcTest
IOCSEM_MCDC_TEST_OBJECT := $(BUILD_DIR)/tests/IocSemanticsMcdcTest.o
$(IOCSEM_MCDC_TEST_OBJECT): tests/IocSemanticsMcdcTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) -I./Shell $(CXXFLAGS) -c $< -o $@
$(IOCSEM_MCDC_TEST_TARGET): $(IOCSEM_MCDC_TEST_OBJECT) $(PVA_LINK_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS) $(PARASIOC_CORE_OBJECTS) | $(PARAS_GENERATED_DBD)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-iocsem-mcdc: $(IOCSEM_MCDC_TEST_TARGET)
	./$(IOCSEM_MCDC_TEST_TARGET)
# Access security (IOC/AccessSecurity.h): .acf grammar, rules, IOC access.
# Then end to end: paras-ioc with asSetFilename, CA rights and PVA refusals.
ACCESS_SECURITY_TEST_TARGET := $(BUILD_DIR)/AccessSecurityTest
ACCESS_SECURITY_TEST_OBJECT := $(BUILD_DIR)/tests/AccessSecurityTest.o
$(ACCESS_SECURITY_TEST_OBJECT): tests/AccessSecurityTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) -I./Shell $(CXXFLAGS) -c $< -o $@
$(ACCESS_SECURITY_TEST_TARGET): $(ACCESS_SECURITY_TEST_OBJECT) $(PVA_LINK_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS) $(PARASIOC_CORE_OBJECTS) | $(PARAS_GENERATED_DBD)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-access-security: $(ACCESS_SECURITY_TEST_TARGET) $(if $(filter LINUX,$(OS)),$(BUILD_DIR)/paras-ioc)
	./$(ACCESS_SECURITY_TEST_TARGET)
	$(if $(filter LINUX,$(OS)),$(if $(filter y,$(call paras_on,PARAS_PROTO_CA)),python3 tests/access_security_test.py $(BUILD_DIR)/paras-ioc,@echo "test-access-security: end-to-end CA/PVA part skipped (needs PARAS_PROTO_CA=y)"))
.PHONY: test-access-security
PARSERS_MCDC_TEST_TARGET := $(BUILD_DIR)/ParsersMcdcTest
PARSERS_MCDC_TEST_OBJECT := $(BUILD_DIR)/tests/ParsersMcdcTest.o
$(PARSERS_MCDC_TEST_OBJECT): tests/ParsersMcdcTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) -I. $(CXXFLAGS) -c $< -o $@
$(PARSERS_MCDC_TEST_TARGET): $(PARSERS_MCDC_TEST_OBJECT) $(PVA_LINK_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS) $(PARASIOC_CORE_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-parsers-mcdc: $(PARSERS_MCDC_TEST_TARGET)
	./$(PARSERS_MCDC_TEST_TARGET)
.PHONY: test-pvawire-mcdc test-iocsem-mcdc test-parsers-mcdc

CONSOLE_LINE_TEST_TARGET := $(BUILD_DIR)/ConsoleLineEditorTest
CONSOLE_LINE_TEST_OBJECT := $(BUILD_DIR)/tests/ConsoleLineEditorTest.o
$(CONSOLE_LINE_TEST_OBJECT): tests/ConsoleLineEditorTest.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) -I. $(CXXFLAGS) -c $< -o $@
$(CONSOLE_LINE_TEST_TARGET): $(CONSOLE_LINE_TEST_OBJECT)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-console-line-editor: $(CONSOLE_LINE_TEST_TARGET)
	./$(CONSOLE_LINE_TEST_TARGET)
.PHONY: test-console-line-editor

$(NTNDARRAY_TEST_TARGET): $(NTNDARRAY_TEST_OBJECT) $(PVA_CPP_OBJECTS) $(COMMON_CPP_OBJECTS) $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) $(FREERTOS_OBJECTS) $(PARASIOC_CORE_OBJECTS) | $(PARAS_GENERATED_DBD)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-ntndarray: $(NTNDARRAY_TEST_TARGET)
	./$(NTNDARRAY_TEST_TARGET)
.PHONY: test-ntndarray


# Build the reference configurations in separate trees to catch code that
# only compiles with every component enabled.
# Every optional IOC component off. One protocol must stay selected, so the
# all-off builds keep the default protocol choice (PVA) and, separately, the
# CA-only image is built with the same components off.
PARAS_ALL_OFF := $(foreach o,$(filter-out $(PARAS_PROTOCOL_OPTIONS),$(PARAS_ALL_OPTIONS)),$(o)=n)
# Code that runs on an RTOS must not use C-library extensions that newlib
# hides in strict ISO C++ (-std=c++17), such as the M_PI family of math
# constants (glibc on Linux provides them, so Linux builds cannot catch this).
PORTABLE_SOURCE_DIRS := IOC PVA CA Core Registry RecordSupport DeviceSupport Scanner Shell OSAL/common
NON_ISO_MATH := M_PI|M_PI_2|M_PI_4|M_1_PI|M_2_PI|M_2_SQRTPI|M_E|M_LOG2E|M_LOG10E|M_LN2|M_LN10|M_SQRT2|M_SQRT1_2
check-portability:
	@found=$$(grep -rnwE '$(NON_ISO_MATH)' --include='*.c' --include='*.cpp' --include='*.h' $(wildcard $(PORTABLE_SOURCE_DIRS)) || true); \
	 if [ -n "$$found" ]; then echo "$$found"; \
	   echo "check-portability: non-ISO math constants in portable code (newlib on RTEMS hides them); define the constant instead"; exit 1; \
	 else echo "check-portability: no non-ISO math constants in portable code"; fi
.PHONY: check-portability

# check-osal: code built into an RTOS image reaches the operating system only
# through the OSAL (OSAL/*): no native threads, mutexes, atomics (use
# osal::Atomic), clocks, sleeps or sockets. Host programs (Client/, Archiver/,
# tools/, tests/, Demo Linux mains) are Linux-only and not checked.
# Exception: Shell/Console/FreeRTOSConsole.cpp reads stdin with poll()/read()
# inside #if __linux__, for the FreeRTOS and uC/OS-III POSIX simulators.
OSAL_CHECK_DIRS := IOC Scanner CA PVA DeviceSupport RecordSupport Registry Shell Core
OSAL_CHECK_EXEMPT := Shell/Console/FreeRTOSConsole.cpp Shell/Console/LinuxConsole.cpp
OSAL_CHECK_PATTERN := std::thread\b|std::this_thread|std::(recursive_|timed_)?mutex|std::condition_variable|std::lock_guard|std::unique_lock|std::atomic<|std::chrono|pthread_|\busleep\(|\bnanosleep\(|\#include <(thread|mutex|chrono|condition_variable|atomic|pthread\.h|termios\.h|sys/socket\.h|unistd\.h|netinet/[a-z]+\.h|arpa/inet\.h|poll\.h|netdb\.h)>
check-osal:
	@bad=$$(grep -rnE '$(OSAL_CHECK_PATTERN)' $(OSAL_CHECK_DIRS) --include=*.cpp --include=*.h --include=*.c \
	    $(foreach f,$(OSAL_CHECK_EXEMPT),--exclude=$(notdir $(f))) | grep -vE ':[0-9]+:[[:space:]]*(/\*|\*|//)'); \
	if [ -n "$$bad" ]; then echo "$$bad"; echo "check-osal: native OS API outside the OSAL (see above)"; exit 1; fi; \
	echo "check-osal: PASS (RTOS image code uses only the OSAL)"
.PHONY: check-osal

check-configs: check-osal check-portability check-hal check-licenses
	$(MAKE) OS=$(OS) BUILD_DIR=build/check-default PARAS_CONFIG=config/paras.config all
	$(MAKE) OS=$(OS) BUILD_DIR=build/check-minimal PARAS_CONFIG=config/minimal.config all
	$(MAKE) OS=$(OS) BUILD_DIR=build/check-none PARAS_CONFIG=config/paras.config $(PARAS_ALL_OFF) all
	$(MAKE) OS=$(OS) BUILD_DIR=build/check-ca PARAS_CONFIG=config/ca.config all
	$(MAKE) OS=$(OS) BUILD_DIR=build/check-ca-none PARAS_CONFIG=config/ca.config $(PARAS_ALL_OFF) all
	$(MAKE) OS=$(OS) BUILD_DIR=build/check-ca-pva PARAS_CONFIG=config/ca_pva.config all
	@echo "check-configs: default, minimal, all-off, CA-only, CA all-off and CA+PVA configurations build"
.PHONY: check-configs

# ---- Interactive configuration (docs/BUILD_CONFIGURATION.md) -----------------------
# make menuconfig                       edit .config (starts from .config, else the defaults)
# make menuconfig PRESET=config/ca.config   start from a preset
# make defconfig [PRESET=config/ca.config]  write .config without the menu
# Builds use .config when it exists (PARAS_CONFIG=<file> still overrides it).
MENUCONFIG := python3 tools/menuconfig.py --defaults config/paras.config --components config/components.mk --os $(OS)
menuconfig:
	@$(MENUCONFIG) --start $(if $(PRESET),$(PRESET),$(if $(wildcard .config),.config,config/paras.config)) --out .config
	@if [ -f .config ]; then $(MAKE) -s --no-print-directory OS=$(OS) PARAS_CONFIG=.config check-config; fi
defconfig:
	@$(MENUCONFIG) --start $(if $(PRESET),$(PRESET),config/paras.config) --out .config --batch
	@$(MAKE) -s --no-print-directory OS=$(OS) PARAS_CONFIG=.config check-config
# Validation only: the rules in config/components.mk run when this Makefile is read.
test-menuconfig:
	python3 tests/menuconfig_test.py
check-config:
	@echo "$(PARAS_CONFIG): valid for OS=$(OS) ($(words $(PARAS_SELECTED_OPTIONS)) of $(words $(PARAS_ALL_OPTIONS)) options selected)"
.PHONY: menuconfig defconfig check-config test-menuconfig

# ---- Version and release archive (docs/RELEASING.md) -------------------------------
.PHONY: version dist
version:
	@echo "PARAS $(PARAS_VERSION)"

# Licence information (docs/THIRD_PARTY.md): every source file LicenseRef-PARAS,
# no third-party downloads in this tree, no GPL-only Qt module in a Qt project.
.PHONY: check-licenses test-licenses
check-licenses:
	@python3 tools/check_licenses.py
test-licenses:
	@python3 tests/check_licenses_test.py

# PARAS-<version>.tar.gz: the source tree, without build output or VCS data.
dist: check-licenses
	@tar --exclude='./build' --exclude='./lib' --exclude='./bin' --exclude='./include' --exclude='./cfg' --exclude='./dbd' --exclude='./coverage' --exclude='./coverage-mcdc' --exclude='./.git' --exclude='__pycache__' --exclude='./PARAS-*.tar.gz' --exclude='*.profraw' --exclude='*.profdata' --exclude='*.gcda' \
	     --exclude='./runs' \
	     --exclude='./.config' --exclude='./.config.old' \
	     --exclude='./third_party' \
	     --exclude='.qmake.stash' \
	     --exclude='*.orig' --exclude='*.rej' \
	     --transform 's,^\.,PARAS-$(PARAS_VERSION),' -czf $${TMPDIR:-/tmp}/PARAS-$(PARAS_VERSION).tar.gz.$$$$ . && \
	 mv $${TMPDIR:-/tmp}/PARAS-$(PARAS_VERSION).tar.gz.$$$$ PARAS-$(PARAS_VERSION).tar.gz
	@echo "PARAS-$(PARAS_VERSION).tar.gz"


# ============================================================================
# PARAS-FRAMEWORK (docs/FRAMEWORK.md)
#
#   make OS=LINUX PARAS_CONFIG=config/ca_pva.config framework      library + paras-ioc
#   make OS=LINUX PARAS_CONFIG=config/ca_pva.config install PREFIX=/opt/paras-framework
#
# libparas-framework.a holds the IOC core, the selected protocol servers,
# record and device support, the OSAL for $(OS) and the paras::Ioc API, so an
# application or a support module is built OUTSIDE this tree against the
# installed headers (pkg-config paras-framework).
# ============================================================================

FRAMEWORK_CPP_SOURCES := Framework/ParasIoc.cpp Framework/ParasIocMain.cpp Framework/ParasStartup.cpp Framework/ParasTimeSync.cpp Framework/ParasEntropyShow.cpp
FRAMEWORK_CPP_OBJECTS := $(FRAMEWORK_CPP_SOURCES:%.cpp=$(BUILD_DIR)/%.o)
FRAMEWORK_BUILTIN_DBD_SRC := $(PARAS_GENERATED_DIR)/paras_builtin_dbd.cpp
FRAMEWORK_BUILTIN_DBD_OBJ := $(BUILD_DIR)/generated/paras_builtin_dbd.o

# The framework's own device() mappings, compiled in (no .dbd file needed).
$(FRAMEWORK_BUILTIN_DBD_SRC): $(PARAS_GENERATED_DBD)
	@mkdir -p $(dir $@)
	@{ echo '/* Generated from $(PARAS_GENERATED_DBD). Do not edit. */'; \
	   echo 'extern const char paras_builtin_dbd_text[];'; \
	   echo 'const char paras_builtin_dbd_text[] ='; \
	   sed -e 's/\\/\\\\/g' -e 's/"/\\"/g' -e 's/^/"/' -e 's/$$/\\n"/' $<; \
	   echo '"";'; } > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; echo " GEN $@"; fi

$(FRAMEWORK_BUILTIN_DBD_OBJ): $(FRAMEWORK_BUILTIN_DBD_SRC)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

FRAMEWORK_LIB_OBJECTS := \
    $(PARASIOC_CORE_OBJECTS) \
    $(COMMON_CPP_OBJECTS) \
    $(COMMON_OSAL_CPP_OBJECTS) \
    $(OSAL_CPP_OBJECTS) \
    $(OSAL_C_OBJECTS) \
    $(PVA_LINK_OBJECTS) \
    $(if $(call paras_on,PARAS_PROTO_CA),$(CA_CPP_OBJECTS)) \
    $(if $(call paras_on,PARAS_PROTO_PVA),$(BUILD_DIR)/Demo/PVAServerDemo/PVAServerDemo.o) \
    $(FRAMEWORK_CPP_OBJECTS) \
    $(FRAMEWORK_BUILTIN_DBD_OBJ)

FRAMEWORK_LIB := $(BUILD_DIR)/libparas-framework.a
PARAS_IOC_TARGET := $(BUILD_DIR)/paras-ioc

$(FRAMEWORK_LIB): $(FRAMEWORK_LIB_OBJECTS)
	@rm -f $@
	$(AR) rcs $@ $^
	@echo " PARAS-FRAMEWORK library: $@"

# paras-ioc: the standard IOC (EPICS softIoc), built only from the library.
$(BUILD_DIR)/Framework/paras-ioc-main.o: Framework/paras-ioc-main.cpp | $(PARAS_CONFIG_HEADER)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(PARAS_IOC_TARGET): $(BUILD_DIR)/Framework/paras-ioc-main.o $(FRAMEWORK_LIB) $(FREERTOS_OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
	@echo " paras-ioc: $@"

DEPENDENCIES += $(FRAMEWORK_CPP_OBJECTS:.o=.d) $(BUILD_DIR)/Framework/paras-ioc-main.d

.PHONY: framework framework-lib install uninstall test-framework
framework-lib: $(FRAMEWORK_LIB)
ifeq ($(OS),LINUX)
framework: $(FRAMEWORK_LIB) $(PARAS_IOC_TARGET) $(CLIENT_LIB_TARGET)
all: framework
else
framework: $(FRAMEWORK_LIB)
endif

# ---- install-base: an installed PARAS for applications (as EPICS base) ----------
# Copies every target built in this tree (lib/<target>, include/, cfg/<target>.mk,
# bin/<target>, dbd/) to INSTALL_LOCATION, with makeApp.py, the TOP templates, and
# what App TOPs read from PARAS: tools/pva_client.py (Python PVA client of their
# tests) and tests/spva/make_test_pki.py (test certificates). (The Qt
# applications' configurations are in paras-apps since 5.7.0.)
# An App TOP whose configure/RELEASE names that location links against it and
# never compiles PARAS (PARAS_BASE_BUILD defaults to NO there). Build the targets
# first: make in an App TOP (TARGETS=...), or make OS=... libs here.
#   make install-base INSTALL_LOCATION=/opt/paras/5.0.4
INSTALL_LOCATION ?=
# INSTALL_STRIP=YES: without debug information (much smaller).
INSTALL_STRIP ?= NO
PARAS_INSTALL_TARGETS = $(foreach t,$(notdir $(basename $(wildcard cfg/*.mk))),$(if $(wildcard lib/$(t)/*.a),$(t)))
.PHONY: install-base
install-base:
	@test -n "$(INSTALL_LOCATION)" || { echo "make install-base INSTALL_LOCATION=<dir>"; exit 1; }
	@test -n "$(PARAS_INSTALL_TARGETS)" || { echo "nothing built yet: make in an App TOP (or make OS=... libs here) first"; exit 1; }
	@test "$(abspath $(INSTALL_LOCATION))" != "$(CURDIR)" || { echo "INSTALL_LOCATION is this source tree"; exit 1; }
	@D=$(abspath $(INSTALL_LOCATION)); mkdir -p $$D/cfg $$D/lib $$D/include/os && \
	 for t in $(PARAS_INSTALL_TARGETS); do \
	   rm -rf $$D/lib/$$t $$D/include/os/$$t $$D/bin/$$t && mkdir -p $$D/lib/$$t && \
	   cp -a lib/$$t/*.a $$D/lib/$$t/ && \
	   for so in lib/$$t/*.so; do [ -e $$so ] || continue; tgt=$$(readlink $$so); cp -a $$so $$D/lib/$$t/; \
	     if [ -n "$$tgt" ]; then cp -a lib/$$t/$$tgt $$D/lib/$$t/; \
	       for l in $$so.*; do [ "$$(readlink $$l)" != "$$tgt" ] || cp -a $$l $$D/lib/$$t/; done; fi; \
	   done && \
	   cp cfg/$$t.mk $$D/cfg/ && \
	   { [ ! -d include/os/$$t ] || cp -a include/os/$$t $$D/include/os/; } && \
	   { [ ! -d bin/$$t ] || { mkdir -p $$D/bin && cp -a bin/$$t $$D/bin/; }; } || exit 1; \
	 done && \
	 rm -rf $$D/include/paras && cp -a include/paras $$D/include/ && \
	 { [ ! -d dbd ] || cp -a dbd $$D/; } && \
	 cp VERSION LICENSE COPYRIGHT CHANGELOG.md $$D/ && \
	 mkdir -p $$D/tools && cp -a tools/makeApp.py tools/check_licenses.py tools/pva_client.py tools/ca_client.py $$D/tools/ && \
	 install -D -m 644 tests/spva/make_test_pki.py $$D/tests/spva/make_test_pki.py && \
	 rm -rf $$D/templates && cp -a templates $$D/ && \
	 if [ -n "$(filter FREERTOS_ZYNQMP%,$(PARAS_INSTALL_TARGETS))" ]; then \
	   install -D -m 644 OSAL/FreeRTOS/zynqmp/paras_entropy.c $$D/OSAL/FreeRTOS/zynqmp/paras_entropy.c; fi && \
	 if [ "$(INSTALL_STRIP)" = YES ]; then \
	   find $$D/lib -name '*.so*' -type f -exec strip --strip-debug {} + ; \
	   find $$D/lib/LINUX $$D/lib/RTEMS* -name '*.a' -exec strip --strip-debug {} + 2>/dev/null; \
	   [ ! -d $$D/bin ] || find $$D/bin -type f -exec strip --strip-debug {} + 2>/dev/null; true; fi && \
	 { echo "PARAS $(PARAS_VERSION), installed (libraries only) from $(CURDIR)"; \
	   echo "targets: $$(ls $$D/cfg | sed 's/\.mk$$//' | tr '\n' ' ')"; } > $$D/INSTALLED && \
	 echo " PARAS $(PARAS_VERSION) -> $$D: $(PARAS_INSTALL_TARGETS) (all installed: $$(ls $$D/cfg | sed 's/\.mk$$//' | tr '\n' ' '))"

# ---- install ------------------------------------------------------------------------
PREFIX ?= /usr/local
DESTDIR ?=
FRAMEWORK_HEADER_DIRS := CA Core OSAL IOC PVA Registry RecordSupport DeviceSupport Scanner Shell Client Hal Driver
FRAMEWORK_INCLUDE_SUBDIRS := CA Core OSAL IOC PVA Registry RecordSupport DeviceSupport Scanner Shell Client Hal Driver
FRAMEWORK_TOOLS := $(wildcard $(BUILD_DIR)/paras-pvget $(BUILD_DIR)/paras-pvput $(BUILD_DIR)/paras-pvmonitor \
    $(BUILD_DIR)/paras-pvinfo $(BUILD_DIR)/paras-pvcall $(BUILD_DIR)/paras-caget $(BUILD_DIR)/paras-caput \
    $(BUILD_DIR)/paras-camonitor $(BUILD_DIR)/paras-cainfo)
FRAMEWORK_INC := $(DESTDIR)$(PREFIX)/include/paras

install: framework client-tools
	@echo " INSTALL PARAS-FRAMEWORK $(PARAS_VERSION) ($(PARAS_PROTOCOLS_TEXT), $(OS)) -> $(DESTDIR)$(PREFIX)"
	@mkdir -p $(FRAMEWORK_INC) $(DESTDIR)$(PREFIX)/lib/pkgconfig $(DESTDIR)$(PREFIX)/bin \
	          $(DESTDIR)$(PREFIX)/share/paras/dbd $(DESTDIR)$(PREFIX)/share/paras/examples
	@for d in $(FRAMEWORK_HEADER_DIRS); do \
	   find $$d -name '*.h' ! -path 'OSAL/Linux/*' ! -path 'OSAL/FreeRTOS/*' ! -path 'OSAL/RTEMS/*' ! -path 'OSAL/uCOS3/*' \
	        ! -path 'Client/tools/*' | while read h; do install -D -m 644 $$h $(FRAMEWORK_INC)/$$h; done; done
	@install -m 644 Framework/*.h $(FRAMEWORK_INC)/
	@install -m 644 $(PARAS_CONFIG_HEADER) $(FRAMEWORK_INC)/paras_config.h
	@install -m 644 Demo/PVAServerDemo/PVAServerDemo.h $(FRAMEWORK_INC)/PVAServerDemo.h
	@install -m 644 $(FRAMEWORK_LIB) $(CLIENT_LIB_TARGET) $(DESTDIR)$(PREFIX)/lib/
	@install -m 644 $(PARAS_GENERATED_DBD) $(DESTDIR)$(PREFIX)/share/paras/dbd/
	@install -m 755 $(PARAS_IOC_TARGET) $(FRAMEWORK_TOOLS) $(DESTDIR)$(PREFIX)/bin/
	@cp -r examples/framework/. $(DESTDIR)$(PREFIX)/share/paras/examples/
	@mkdir -p $(DESTDIR)$(PREFIX)/share/paras/examples/hal && cp -r examples/hal/. $(DESTDIR)$(PREFIX)/share/paras/examples/hal/
	@install -m 644 $(PARAS_CONFIG) $(DESTDIR)$(PREFIX)/share/paras/paras.config
	@# The licence goes with the installed libraries and programs.
	@mkdir -p $(DESTDIR)$(PREFIX)/share/doc/paras
	@install -m 644 LICENSE COPYRIGHT $(DESTDIR)$(PREFIX)/share/doc/paras/
	@{ echo 'prefix=$(PREFIX)'; \
	   echo 'includedir=$${prefix}/include/paras'; \
	   echo 'libdir=$${prefix}/lib'; \
	   echo 'dbddir=$${prefix}/share/paras/dbd'; \
	   echo 'protocols=$(PARAS_PROTOCOLS_TEXT)'; \
	   echo 'os=$(OS)'; \
   echo 'hal=$(if $(PARAS_HAL_BACKEND),$(PARAS_HAL_BACKEND),none)'; \
	   echo; \
	   echo 'Name: PARAS-FRAMEWORK'; \
	   echo 'Description: PARAS IOC framework (EPICS-compatible pvAccess/Channel Access IOC, record and device support)'; \
	   echo 'Version: $(PARAS_VERSION)'; \
	   echo 'Cflags: -std=c++11 $(OS_DEFINES) $(if $(PARAS_HAL_BACKEND),-DPARAS_HAL_BACKEND_$(shell echo $(PARAS_HAL_BACKEND) | tr a-z A-Z)) -I$${prefix}/include -I$${includedir} $(foreach d,$(FRAMEWORK_INCLUDE_SUBDIRS),-I$${includedir}/$(d))'; \
	   echo 'Libs: -L$${libdir} -lparas-framework $(OS_LDLIBS)$(if $(call paras_on,PARAS_PROTO_SPVA), $(SPVA_LDLIBS))$(if $(findstring --coverage,$(CXXFLAGS)), --coverage)'; \
	 } > $(DESTDIR)$(PREFIX)/lib/pkgconfig/paras-framework.pc
	@echo " done: export PKG_CONFIG_PATH=$(PREFIX)/lib/pkgconfig  (pkg-config --cflags --libs paras-framework)"

# ---- Libraries: lib/<OS>, include/, cfg/<OS>.mk (docs/APPS.md) ---------------------
# The core's three libraries, for applications in their own TOP (its
# configure/RELEASE points at this tree, as an EPICS TOP points at base):
#   libparas-core    OSAL, logging, the pvAccess codec, the CA wire format and,
#                    with SPVA, the TLS parts shared by server and client
#   libparas-client  the PARAS client (PVA, CA) and the certificate-status
#                    monitor; needs core
#   libparas-server  the IOC: database, records, device support, scanners,
#                    shell, PVA/SPVA and CA servers, paras::Ioc; needs client, core
# Linux builds each as .so (development: rebuild the core, relink nothing) and
# as .a (an application's `make dist` links statically); RTOS targets .a only.
# Headers go to include/paras/<dir>/, this build's paras_config.h to
# include/os/<OS>/, and cfg/<OS>.mk tells an application's Makefile the flags.
PARAS_SONAME_VERSION := $(word 1,$(subst ., ,$(PARAS_VERSION))).$(word 2,$(subst ., ,$(PARAS_VERSION)))
PARAS_CORE_LIB_OBJECTS := $(sort \
    $(COMMON_OSAL_CPP_OBJECTS) $(OSAL_CPP_OBJECTS) $(OSAL_C_OBJECTS) \
    $(addprefix $(BUILD_DIR)/,PVA/PVAWire.o PVA/PVValue.o PVA/TypeDef.o PVA/BufferReader.o PVA/BufferWriter.o \
        PVA/Serialization.o PVA/PVASearchRequest.o PVA/PVASearchResponse.o PVA/BitSet.o PVA/PVABeacon.o \
        CA/CAWire.o CA/CADbr.o IOC/Json.o) \
    $(if $(call paras_on,PARAS_PROTO_SPVA),$(if $(filter mbedtls,$(PARAS_TLS_BACKEND)),\
        $(addprefix $(BUILD_DIR)/PVA/Spva/,SpvaConfig.o Tls/MbedPlatform.o Tls/MbedX509.o \
            Tls/TlsContextMbed.o Tls/TlsSocketMbed.o) $(MBEDTLS_OBJECTS),\
        $(addprefix $(BUILD_DIR)/PVA/Spva/,SpvaConfig.o X509Info.o \
        TlsContext.o TlsSocket.o CertStatus.o))))
PARAS_CLIENT_LIB_OBJECTS := $(sort $(addprefix $(BUILD_DIR)/,Client/ParasClient.o Client/ClientCA.o Client/ClientPVA.o) \
    $(if $(call paras_on,PARAS_PROTO_SPVA),$(if $(filter openssl,$(PARAS_TLS_BACKEND)),$(BUILD_DIR)/PVA/Spva/CertStatusMonitor.o)))
PARAS_SERVER_LIB_OBJECTS := $(filter-out $(PARAS_CORE_LIB_OBJECTS) $(PARAS_CLIENT_LIB_OBJECTS),$(sort $(FRAMEWORK_LIB_OBJECTS)))
PARAS_LIB_NAMES   := core client server
PARAS_STATIC_LIBS := $(foreach n,$(PARAS_LIB_NAMES),$(PARAS_LIB_DIR)/libparas-$(n).a)
PARAS_SHARED_LIBS := $(if $(filter LINUX,$(OS)),$(foreach n,$(PARAS_LIB_NAMES),$(PARAS_LIB_DIR)/libparas-$(n).so))
PARAS_LIB_LDLIBS  := $(OS_LDLIBS)$(if $(call paras_on,PARAS_PROTO_SPVA), $(SPVA_LDLIBS))

$(PARAS_LIB_DIR)/libparas-core.a: $(PARAS_CORE_LIB_OBJECTS)
$(PARAS_LIB_DIR)/libparas-client.a: $(PARAS_CLIENT_LIB_OBJECTS)
$(PARAS_LIB_DIR)/libparas-server.a: $(PARAS_SERVER_LIB_OBJECTS)
$(PARAS_STATIC_LIBS):
	@mkdir -p $(dir $@)
	@rm -f $@
	$(AR) rcs $@ $^

# libparas-X.so -> libparas-X.so.<version>; soname libparas-X.so.MAJOR.MINOR, so a
# patch release of the core reaches every application without relinking.
$(PARAS_LIB_DIR)/libparas-core.so: $(PARAS_CORE_LIB_OBJECTS)
$(PARAS_LIB_DIR)/libparas-client.so: $(PARAS_CLIENT_LIB_OBJECTS) $(PARAS_LIB_DIR)/libparas-core.so
$(PARAS_LIB_DIR)/libparas-server.so: $(PARAS_SERVER_LIB_OBJECTS) $(PARAS_LIB_DIR)/libparas-client.so $(PARAS_LIB_DIR)/libparas-core.so
$(PARAS_SHARED_LIBS):
	@mkdir -p $(dir $@)
	$(CXX) -shared -Wl,-soname,$(notdir $@).$(PARAS_SONAME_VERSION) -Wl,--no-undefined -Wl,-rpath,'$$ORIGIN' -o $@.$(PARAS_VERSION) \
	    $(filter %.o,$^) -L$(PARAS_LIB_DIR) $(patsubst lib%.so,-l%,$(notdir $(filter %.so,$^))) \
	    $(LDFLAGS) $(PARAS_LIB_LDLIBS)
	@ln -sf $(notdir $@).$(PARAS_VERSION) $@.$(PARAS_SONAME_VERSION)
	@ln -sf $(notdir $@).$(PARAS_VERSION) $@

# Headers, laid out as `make install` does, and this build's paras_config.h.
PARAS_INCLUDE_STAMP := include/os/$(PARAS_TARGET)/paras_config.h
$(PARAS_INCLUDE_STAMP): $(PARAS_CONFIG_HEADER) $(shell find $(FRAMEWORK_HEADER_DIRS) Framework -name '*.h' 2>/dev/null)
	@for d in $(FRAMEWORK_HEADER_DIRS); do \
	   find $$d -name '*.h' ! -path 'OSAL/Linux/*' ! -path 'OSAL/FreeRTOS/*' ! -path 'OSAL/RTEMS/*' ! -path 'OSAL/uCOS3/*' \
	        ! -path 'Client/tools/*' | while read h; do install -D -m 644 $$h include/paras/$$h; done; done
	@install -m 644 Framework/*.h include/paras/
	@install -m 644 Demo/PVAServerDemo/PVAServerDemo.h include/paras/PVAServerDemo.h
	@install -D -m 644 $(PARAS_CONFIG_HEADER) $@
	@echo " include/paras, $@"

# cfg/<target>.mk: the flags of this core build, for configure/RULES_APP.
PARAS_CFG := cfg/$(PARAS_TARGET).mk
$(PARAS_CFG): $(PARAS_INCLUDE_STAMP) VERSION
	@mkdir -p cfg
	@{ echo '# Generated by the PARAS core build ($(PARAS_TARGET), $(PARAS_CONFIG)). Do not edit.'; \
	   echo 'PARAS_CORE_TARGET := $(PARAS_TARGET)'; \
	   echo 'PARAS_CORE_OS := $(OS)'; \
	   echo 'PARAS_CORE_VERSION := $(PARAS_VERSION)'; \
	   echo 'PARAS_CORE_PROTOCOLS := $(PARAS_PROTOCOLS_TEXT)'; \
	   echo 'PARAS_CORE_CPPFLAGS := $(OS_DEFINES)$(if $(PARAS_HAL_BACKEND), -DPARAS_HAL_BACKEND_$(shell echo $(PARAS_HAL_BACKEND) | tr a-z A-Z))'; \
	   echo 'PARAS_CORE_INCLUDE_SUBDIRS := $(FRAMEWORK_INCLUDE_SUBDIRS)'; \
	   echo 'PARAS_CORE_CXXFLAGS := -std=c++11 $(OS_CXXFLAGS)'; \
	   echo 'PARAS_CORE_LDFLAGS := $(OS_LDFLAGS)'; \
	   echo 'PARAS_CORE_LDLIBS := $(PARAS_LIB_LDLIBS)'; \
	   echo 'PARAS_CORE_SHARED := $(if $(PARAS_SHARED_LIBS),YES,NO)'; \
	   $(PARAS_CFG_EXTRA) \
	 } > $@
	@sed -i 's|$(CURDIR)/|$$(PARAS)/|g' $@
	@echo " $@"

.PHONY: libs bins clean-libs
libs: $(PARAS_STATIC_LIBS) $(PARAS_SHARED_LIBS) $(PARAS_EXTRA_LIBS) $(PARAS_INCLUDE_STAMP) $(PARAS_CFG)
framework: libs
# bin/<OS>: paras-ioc and the client tools, for applications' tests and users
# (as EPICS base's bin/<arch>).
ifeq ($(OS),LINUX)
bins: $(PARAS_IOC_TARGET) $(CLIENT_TOOLS_TARGET) $(PARAS_GENERATED_DBD) $(if $(call paras_on,PARAS_PROTO_CA),$(if $(call paras_on,PARAS_PROTO_PVA),$(CAPVASERVER_TARGET))) $(if $(call paras_on,PARAS_PROTO_PVA),$(PVASERVER_TARGET))
	@mkdir -p bin/$(OS)
	@for f in $(PARAS_IOC_TARGET) $(BUILD_DIR)/paras-client $(wildcard $(BUILD_DIR)/paras-pv* $(BUILD_DIR)/paras-ca*) \
	          $(wildcard $(CAPVASERVER_TARGET) $(PVASERVER_TARGET)); do cp -p $$f bin/$(OS)/; done
	@install -D -m 644 $(PARAS_GENERATED_DBD) dbd/parasSupport.dbd
	@echo " bin/$(OS): paras-ioc, the client tools and the demo servers; dbd/parasSupport.dbd"
all: bins
framework: bins
endif
clean-libs:
	rm -rf lib/$(PARAS_TARGET) include/os/$(PARAS_TARGET) cfg/$(PARAS_TARGET).mk bin/$(PARAS_TARGET)
	@if [ ! -d lib ] || [ -z "$$(ls lib)" ]; then rm -rf lib include cfg bin dbd; fi
clean: clean-libs

# st.cmd syntax, linked from the static libraries (the way an application links).
ifeq ($(OS),LINUX)
$(BUILD_DIR)/StartupParseTest: tests/StartupParseTest.cpp $(PARAS_STATIC_LIBS) $(PARAS_INCLUDE_STAMP)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -IFramework -o $@ $< $(LDFLAGS) \
	    $(PARAS_LIB_DIR)/libparas-server.a $(PARAS_LIB_DIR)/libparas-client.a $(PARAS_LIB_DIR)/libparas-core.a $(PARAS_LIB_LDLIBS)
test-startup-parse: $(BUILD_DIR)/StartupParseTest
	./$(BUILD_DIR)/StartupParseTest
test: test-startup-parse
.PHONY: test-startup-parse
endif

uninstall:
	rm -rf $(DESTDIR)$(PREFIX)/include/paras $(DESTDIR)$(PREFIX)/share/paras $(DESTDIR)$(PREFIX)/share/doc/paras \
	       $(DESTDIR)$(PREFIX)/lib/libparas-framework.a $(DESTDIR)$(PREFIX)/lib/libParasClient.a \
	       $(DESTDIR)$(PREFIX)/lib/pkgconfig/paras-framework.pc $(DESTDIR)$(PREFIX)/bin/paras-ioc

# Install into a scratch prefix and build the example application and support
# module there, OUTSIDE this tree, with pkg-config only; then run them.
test-framework: framework client-tools
	bash tests/framework_test.sh $(OS) "$(PARAS_CONFIG)"
# The framework test checks over both protocols, so it runs with CA+PVA builds.
ifeq ($(OS),LINUX)
ifneq ($(and $(call paras_on,PARAS_PROTO_CA),$(call paras_on,PARAS_PROTO_PVA)),)
test: test-framework
endif
endif

# make help, make help-<topic>: build and run instructions (config/help.mk)
include config/help.mk
