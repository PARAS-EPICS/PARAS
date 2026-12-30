# SPDX-License-Identifier: LicenseRef-PARAS
# ============================================================================
# PARAS component catalog
#
# Maps each selectable option in config/paras.config to:
#   _SOURCES   C++ sources compiled when the option is y
#   _REQUIRES  options that must also be y
#   _RECORD/_IMPL/_DTYP   (device support only) the generated DBD line
#                          device(<RECORD>, CONSTANT, <IMPL>, "<DTYP>")
#
# Produces:
#   PARAS_SELECTED_SOURCES   sources to compile into the IOC core
#   PARAS_CONFIG_HEADER      generated paras_config.h (one 0/1 macro per option)
#   PARAS_GENERATED_DBD      generated parasSupport.dbd
#
# To add a component: add its option to config/paras.config, add its entry
# below and to the matching list, and guard its registration in
# Registry/PARASRegisterRecordDeviceDriver.cpp with #if <option>.
# ============================================================================

# ---- Load configuration -------------------------------------------------------
# A custom file is read first so its settings win; the defaults file then fills
# in every option it does not mention (all options use ?=).
# Default: .config (written by `make menuconfig` / `make defconfig`) when it
# exists, else the defaults file.
PARAS_CONFIG ?= $(if $(wildcard .config),.config,config/paras.config)
ifneq ($(wildcard $(PARAS_CONFIG)),)
    include $(PARAS_CONFIG)
else
    $(error PARAS_CONFIG file '$(PARAS_CONFIG)' not found)
endif
ifneq ($(abspath $(PARAS_CONFIG)),$(abspath config/paras.config))
    include config/paras.config
endif

# ---- Network protocols ----------------------------------------------------------
# Their sources are listed in the Makefile (PVA_TRANSPORT_CPP_SOURCES,
# CA_CPP_SOURCES) because they build whole applications, not IOC-core parts.
PARAS_PROTOCOL_OPTIONS := PARAS_PROTO_PVA PARAS_PROTO_CA

# Secure PVA: TLS for the pvAccess server. Not one of the protocols above
# (it adds to PVA, it is not an alternative to it). Its sources join the PVA
# transport in the Makefile (SPVA_CPP_SOURCES).
# TLS library (PARAS_TLS_BACKEND):
#   openssl  Linux default: PKCS#12 keychain, certificate status (OCSP over
#            the PARAS client, so PARAS_CLIENT=y)
#   mbedtls  every OS, the default on an RTOS (MBEDTLS_DIR: Mbed TLS 3.6
#            sources): PEM identity, no certificate status
PARAS_SECURITY_OPTIONS := PARAS_PROTO_SPVA
PARAS_TLS_BACKEND ?= $(if $(filter LINUX,$(OS)),openssl,mbedtls)
ifeq ($(filter openssl mbedtls,$(PARAS_TLS_BACKEND)),)
    $(error PARAS_TLS_BACKEND=$(PARAS_TLS_BACKEND): use openssl or mbedtls)
endif
PARAS_PROTO_SPVA_REQUIRES := PARAS_PROTO_PVA
# OpenSSL builds watch certificate status with the PARAS client (menuconfig,
# which shows the Linux defaults, always reads this line).
ifeq ($(PARAS_TLS_BACKEND),openssl)
PARAS_PROTO_SPVA_REQUIRES += PARAS_CLIENT
endif

# ---- Record support -------------------------------------------------------------
PARAS_RECORD_OPTIONS := \
    PARAS_RECORD_AI PARAS_RECORD_AO PARAS_RECORD_BI PARAS_RECORD_BO PARAS_RECORD_LONGIN PARAS_RECORD_LONGOUT \
    PARAS_RECORD_STRINGIN PARAS_RECORD_STRINGOUT \
    PARAS_RECORD_MBBI PARAS_RECORD_MBBO PARAS_RECORD_MBBI_DIRECT PARAS_RECORD_MBBO_DIRECT \
    PARAS_RECORD_CALC PARAS_RECORD_CALCOUT PARAS_RECORD_FANOUT PARAS_RECORD_DFANOUT PARAS_RECORD_SEQ \
    PARAS_RECORD_WAVEFORM PARAS_RECORD_AAO PARAS_RECORD_STRUCTURE PARAS_RECORD_STRUCTURE_ARRAY \
    PARAS_RECORD_NDARRAY

PARAS_RECORD_AI_SOURCES              := RecordSupport/AiRecordSupport.cpp
PARAS_RECORD_AO_SOURCES              := RecordSupport/OutputRecordSupport.cpp
PARAS_RECORD_BI_SOURCES              := RecordSupport/BiRecordSupport.cpp
PARAS_RECORD_BO_SOURCES              := RecordSupport/BoRecordSupport.cpp
PARAS_RECORD_LONGIN_SOURCES          := RecordSupport/ScalarRecordSupport.cpp
PARAS_RECORD_LONGOUT_SOURCES         := RecordSupport/OutputRecordSupport.cpp
PARAS_RECORD_STRINGIN_SOURCES        := RecordSupport/ScalarRecordSupport.cpp
PARAS_RECORD_STRINGOUT_SOURCES       := RecordSupport/OutputRecordSupport.cpp
PARAS_RECORD_MBBI_SOURCES            := RecordSupport/MbbRecordSupport.cpp
PARAS_RECORD_MBBO_SOURCES            := RecordSupport/MbbRecordSupport.cpp
PARAS_RECORD_MBBI_DIRECT_SOURCES     := RecordSupport/MbbRecordSupport.cpp
PARAS_RECORD_MBBO_DIRECT_SOURCES     := RecordSupport/MbbRecordSupport.cpp
PARAS_RECORD_CALC_SOURCES          := RecordSupport/CalcRecordSupport.cpp
PARAS_RECORD_CALCOUT_SOURCES       := RecordSupport/CalcRecordSupport.cpp
PARAS_RECORD_FANOUT_SOURCES        := RecordSupport/CalcRecordSupport.cpp
PARAS_RECORD_DFANOUT_SOURCES       := RecordSupport/CalcRecordSupport.cpp
PARAS_RECORD_SEQ_SOURCES           := RecordSupport/CalcRecordSupport.cpp
PARAS_RECORD_WAVEFORM_SOURCES        := RecordSupport/WaveformRecordSupport.cpp
PARAS_RECORD_AAO_SOURCES             := RecordSupport/WaveformRecordSupport.cpp
PARAS_RECORD_NDARRAY_SOURCES         := RecordSupport/NDArrayRecordSupport.cpp
PARAS_RECORD_STRUCTURE_SOURCES       := RecordSupport/GenericRecordSupport.cpp
PARAS_RECORD_STRUCTURE_ARRAY_SOURCES := RecordSupport/GenericRecordSupport.cpp

# ---- Device support -------------------------------------------------------------
PARAS_DEVICE_OPTIONS := \
    PARAS_DEVICE_AI_SOFT PARAS_DEVICE_AI_TEST PARAS_DEVICE_AO_SOFT \
    PARAS_DEVICE_BI_SOFT PARAS_DEVICE_BO_SOFT \
    PARAS_DEVICE_LONGIN_SOFT PARAS_DEVICE_LONGOUT_SOFT \
    PARAS_DEVICE_STRINGIN_SOFT PARAS_DEVICE_STRINGOUT_SOFT PARAS_DEVICE_WAVEFORM_SOFT PARAS_DEVICE_AAO_SOFT \
    PARAS_DEVICE_AI_RAW_SOFT PARAS_DEVICE_AO_RAW_SOFT \
    PARAS_DEVICE_MBBI_SOFT PARAS_DEVICE_MBBI_RAW_SOFT PARAS_DEVICE_MBBO_SOFT PARAS_DEVICE_MBBO_RAW_SOFT \
    PARAS_DEVICE_MBBI_DIRECT_SOFT PARAS_DEVICE_MBBI_DIRECT_RAW_SOFT \
    PARAS_DEVICE_MBBO_DIRECT_SOFT PARAS_DEVICE_MBBO_DIRECT_RAW_SOFT \
    PARAS_DEVICE_CALC_SOFT PARAS_DEVICE_CALCOUT_SOFT PARAS_DEVICE_FANOUT_SOFT \
    PARAS_DEVICE_DFANOUT_SOFT PARAS_DEVICE_SEQ_SOFT \
    PARAS_DEVICE_STRUCTURE_SOFT PARAS_DEVICE_STRUCTURE_ARRAY_SOFT \
    PARAS_DEVICE_NDARRAY_SOFT PARAS_DEVICE_NDARRAY_SIM \
    PARAS_DEVICE_AI_MODBUS \
    PARAS_DEVICE_AO_MODBUS \
    PARAS_DEVICE_BI_MODBUS \
    PARAS_DEVICE_BO_MODBUS \
    PARAS_DEVICE_LONGIN_MODBUS \
    PARAS_DEVICE_LONGOUT_MODBUS \
    PARAS_DEVICE_MBBI_MODBUS \
    PARAS_DEVICE_MBBO_MODBUS \
    PARAS_DEVICE_MBBI_DIRECT_MODBUS \
    PARAS_DEVICE_MBBO_DIRECT_MODBUS \
    PARAS_DEVICE_AI_STREAM \
    PARAS_DEVICE_AO_STREAM \
    PARAS_DEVICE_BI_STREAM \
    PARAS_DEVICE_BO_STREAM \
    PARAS_DEVICE_LONGIN_STREAM \
    PARAS_DEVICE_LONGOUT_STREAM \
    PARAS_DEVICE_MBBI_STREAM \
    PARAS_DEVICE_MBBO_STREAM \
    PARAS_DEVICE_STRINGIN_STREAM \
    PARAS_DEVICE_STRINGOUT_STREAM \
    PARAS_DEVICE_AI_LLRF \
    PARAS_DEVICE_AO_LLRF \
    PARAS_DEVICE_BI_LLRF \
    PARAS_DEVICE_BO_LLRF \
    PARAS_DEVICE_LONGIN_LLRF \
    PARAS_DEVICE_LONGOUT_LLRF \
    PARAS_DEVICE_WAVEFORM_LLRF \
    PARAS_DEVICE_NDARRAY_LLRF \
    PARAS_DEVICE_AI_DRIVER \
    PARAS_DEVICE_AO_DRIVER \
    PARAS_DEVICE_BI_DRIVER \
    PARAS_DEVICE_BO_DRIVER \
    PARAS_DEVICE_LONGIN_DRIVER \
    PARAS_DEVICE_LONGOUT_DRIVER \
    PARAS_DEVICE_MBBI_DRIVER \
    PARAS_DEVICE_MBBO_DRIVER \
    PARAS_DEVICE_STRINGIN_DRIVER \
    PARAS_DEVICE_STRINGOUT_DRIVER \
    PARAS_DEVICE_WAVEFORM_DRIVER \
    PARAS_DEVICE_AAO_DRIVER

PARAS_DEVICE_AI_SOFT_SOURCES  := DeviceSupport/DevAiSoft.cpp
PARAS_DEVICE_AI_SOFT_REQUIRES := PARAS_RECORD_AI
PARAS_DEVICE_AI_SOFT_RECORD   := ai
PARAS_DEVICE_AI_SOFT_IMPL     := devAiSoft
PARAS_DEVICE_AI_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_AI_TEST_SOURCES  := DeviceSupport/DevAiSoft.cpp DeviceSupport/DevAiTest.cpp
PARAS_DEVICE_AI_TEST_REQUIRES := PARAS_RECORD_AI
PARAS_DEVICE_AI_TEST_RECORD   := ai
PARAS_DEVICE_AI_TEST_IMPL     := devAiTest
PARAS_DEVICE_AI_TEST_DTYP     := Test Channel

PARAS_DEVICE_AO_SOFT_SOURCES  := DeviceSupport/DevSoftOutput.cpp
PARAS_DEVICE_AO_SOFT_REQUIRES := PARAS_RECORD_AO
PARAS_DEVICE_AO_SOFT_RECORD   := ao
PARAS_DEVICE_AO_SOFT_IMPL     := devAoSoft
PARAS_DEVICE_AO_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_BI_SOFT_SOURCES  := DeviceSupport/DevBiSoft.cpp DeviceSupport/DevSoftScalar.cpp
PARAS_DEVICE_BI_SOFT_REQUIRES := PARAS_RECORD_BI
PARAS_DEVICE_BI_SOFT_RECORD   := bi
PARAS_DEVICE_BI_SOFT_IMPL     := devBiSoft
PARAS_DEVICE_BI_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_BO_SOFT_SOURCES  := DeviceSupport/DevSoftOutput.cpp
PARAS_DEVICE_BO_SOFT_REQUIRES := PARAS_RECORD_BO
PARAS_DEVICE_BO_SOFT_RECORD   := bo
PARAS_DEVICE_BO_SOFT_IMPL     := devBoSoft
PARAS_DEVICE_BO_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_LONGIN_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp DeviceSupport/DevLonginSoft.cpp
PARAS_DEVICE_LONGIN_SOFT_REQUIRES := PARAS_RECORD_LONGIN
PARAS_DEVICE_LONGIN_SOFT_RECORD   := longin
PARAS_DEVICE_LONGIN_SOFT_IMPL     := devLonginSoft
PARAS_DEVICE_LONGIN_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_LONGOUT_SOFT_SOURCES  := DeviceSupport/DevSoftOutput.cpp
PARAS_DEVICE_LONGOUT_SOFT_REQUIRES := PARAS_RECORD_LONGOUT
PARAS_DEVICE_LONGOUT_SOFT_RECORD   := longout
PARAS_DEVICE_LONGOUT_SOFT_IMPL     := devLongoutSoft
PARAS_DEVICE_LONGOUT_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_AI_RAW_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp DeviceSupport/DevRawSoft.cpp
PARAS_DEVICE_AI_RAW_SOFT_REQUIRES := PARAS_RECORD_AI
PARAS_DEVICE_AI_RAW_SOFT_RECORD   := ai
PARAS_DEVICE_AI_RAW_SOFT_IMPL     := devAiRawSoft
PARAS_DEVICE_AI_RAW_SOFT_DTYP     := Raw Soft Channel

PARAS_DEVICE_AO_RAW_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp DeviceSupport/DevRawSoft.cpp
PARAS_DEVICE_AO_RAW_SOFT_REQUIRES := PARAS_RECORD_AO
PARAS_DEVICE_AO_RAW_SOFT_RECORD   := ao
PARAS_DEVICE_AO_RAW_SOFT_IMPL     := devAoRawSoft
PARAS_DEVICE_AO_RAW_SOFT_DTYP     := Raw Soft Channel

PARAS_DEVICE_MBBI_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp DeviceSupport/DevRawSoft.cpp
PARAS_DEVICE_MBBI_SOFT_REQUIRES := PARAS_RECORD_MBBI
PARAS_DEVICE_MBBI_SOFT_RECORD   := mbbi
PARAS_DEVICE_MBBI_SOFT_IMPL     := devMbbiSoft
PARAS_DEVICE_MBBI_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_MBBI_RAW_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp DeviceSupport/DevRawSoft.cpp
PARAS_DEVICE_MBBI_RAW_SOFT_REQUIRES := PARAS_RECORD_MBBI
PARAS_DEVICE_MBBI_RAW_SOFT_RECORD   := mbbi
PARAS_DEVICE_MBBI_RAW_SOFT_IMPL     := devMbbiRawSoft
PARAS_DEVICE_MBBI_RAW_SOFT_DTYP     := Raw Soft Channel

PARAS_DEVICE_MBBO_SOFT_SOURCES  := DeviceSupport/DevSoftOutput.cpp
PARAS_DEVICE_MBBO_SOFT_REQUIRES := PARAS_RECORD_MBBO
PARAS_DEVICE_MBBO_SOFT_RECORD   := mbbo
PARAS_DEVICE_MBBO_SOFT_IMPL     := devMbboSoft
PARAS_DEVICE_MBBO_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_MBBO_RAW_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp DeviceSupport/DevRawSoft.cpp
PARAS_DEVICE_MBBO_RAW_SOFT_REQUIRES := PARAS_RECORD_MBBO
PARAS_DEVICE_MBBO_RAW_SOFT_RECORD   := mbbo
PARAS_DEVICE_MBBO_RAW_SOFT_IMPL     := devMbboRawSoft
PARAS_DEVICE_MBBO_RAW_SOFT_DTYP     := Raw Soft Channel

PARAS_DEVICE_MBBI_DIRECT_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp DeviceSupport/DevLonginSoft.cpp
PARAS_DEVICE_MBBI_DIRECT_SOFT_REQUIRES := PARAS_RECORD_MBBI_DIRECT
PARAS_DEVICE_MBBI_DIRECT_SOFT_RECORD   := mbbiDirect
PARAS_DEVICE_MBBI_DIRECT_SOFT_IMPL     := devMbbiDirectSoft
PARAS_DEVICE_MBBI_DIRECT_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_MBBI_DIRECT_RAW_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp DeviceSupport/DevRawSoft.cpp
PARAS_DEVICE_MBBI_DIRECT_RAW_SOFT_REQUIRES := PARAS_RECORD_MBBI_DIRECT
PARAS_DEVICE_MBBI_DIRECT_RAW_SOFT_RECORD   := mbbiDirect
PARAS_DEVICE_MBBI_DIRECT_RAW_SOFT_IMPL     := devMbbiDirectRawSoft
PARAS_DEVICE_MBBI_DIRECT_RAW_SOFT_DTYP     := Raw Soft Channel

PARAS_DEVICE_MBBO_DIRECT_SOFT_SOURCES  := DeviceSupport/DevSoftOutput.cpp
PARAS_DEVICE_MBBO_DIRECT_SOFT_REQUIRES := PARAS_RECORD_MBBO_DIRECT
PARAS_DEVICE_MBBO_DIRECT_SOFT_RECORD   := mbboDirect
PARAS_DEVICE_MBBO_DIRECT_SOFT_IMPL     := devMbboDirectSoft
PARAS_DEVICE_MBBO_DIRECT_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_MBBO_DIRECT_RAW_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp DeviceSupport/DevRawSoft.cpp
PARAS_DEVICE_MBBO_DIRECT_RAW_SOFT_REQUIRES := PARAS_RECORD_MBBO_DIRECT
PARAS_DEVICE_MBBO_DIRECT_RAW_SOFT_RECORD   := mbboDirect
PARAS_DEVICE_MBBO_DIRECT_RAW_SOFT_IMPL     := devMbboDirectRawSoft
PARAS_DEVICE_MBBO_DIRECT_RAW_SOFT_DTYP     := Raw Soft Channel

PARAS_DEVICE_CALC_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp
PARAS_DEVICE_CALC_SOFT_REQUIRES := PARAS_RECORD_CALC
PARAS_DEVICE_CALC_SOFT_RECORD   := calc
PARAS_DEVICE_CALC_SOFT_IMPL     := devCalcSoft
PARAS_DEVICE_CALC_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_CALCOUT_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp
PARAS_DEVICE_CALCOUT_SOFT_REQUIRES := PARAS_RECORD_CALCOUT
PARAS_DEVICE_CALCOUT_SOFT_RECORD   := calcout
PARAS_DEVICE_CALCOUT_SOFT_IMPL     := devCalcoutSoft
PARAS_DEVICE_CALCOUT_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_FANOUT_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp
PARAS_DEVICE_FANOUT_SOFT_REQUIRES := PARAS_RECORD_FANOUT
PARAS_DEVICE_FANOUT_SOFT_RECORD   := fanout
PARAS_DEVICE_FANOUT_SOFT_IMPL     := devFanoutSoft
PARAS_DEVICE_FANOUT_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_DFANOUT_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp
PARAS_DEVICE_DFANOUT_SOFT_REQUIRES := PARAS_RECORD_DFANOUT
PARAS_DEVICE_DFANOUT_SOFT_RECORD   := dfanout
PARAS_DEVICE_DFANOUT_SOFT_IMPL     := devDfanoutSoft
PARAS_DEVICE_DFANOUT_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_SEQ_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp
PARAS_DEVICE_SEQ_SOFT_REQUIRES := PARAS_RECORD_SEQ
PARAS_DEVICE_SEQ_SOFT_RECORD   := seq
PARAS_DEVICE_SEQ_SOFT_IMPL     := devSeqSoft
PARAS_DEVICE_SEQ_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_STRINGIN_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp DeviceSupport/DevStringinSoft.cpp
PARAS_DEVICE_STRINGIN_SOFT_REQUIRES := PARAS_RECORD_STRINGIN
PARAS_DEVICE_STRINGIN_SOFT_RECORD   := stringin
PARAS_DEVICE_STRINGIN_SOFT_IMPL     := devStringinSoft
PARAS_DEVICE_STRINGIN_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_STRINGOUT_SOFT_SOURCES  := DeviceSupport/DevSoftOutput.cpp
PARAS_DEVICE_STRINGOUT_SOFT_REQUIRES := PARAS_RECORD_STRINGOUT
PARAS_DEVICE_STRINGOUT_SOFT_RECORD   := stringout
PARAS_DEVICE_STRINGOUT_SOFT_IMPL     := devStringoutSoft
PARAS_DEVICE_STRINGOUT_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_WAVEFORM_SOFT_SOURCES  := DeviceSupport/DevSoftOutput.cpp
PARAS_DEVICE_WAVEFORM_SOFT_REQUIRES := PARAS_RECORD_WAVEFORM
PARAS_DEVICE_WAVEFORM_SOFT_RECORD   := waveform
PARAS_DEVICE_WAVEFORM_SOFT_IMPL     := devWaveformSoft
PARAS_DEVICE_WAVEFORM_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_AAO_SOFT_SOURCES  := DeviceSupport/DevSoftOutput.cpp
PARAS_DEVICE_AAO_SOFT_REQUIRES := PARAS_RECORD_AAO
PARAS_DEVICE_AAO_SOFT_RECORD   := aao
PARAS_DEVICE_AAO_SOFT_IMPL     := devAaoSoft
PARAS_DEVICE_AAO_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_STRUCTURE_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp
PARAS_DEVICE_STRUCTURE_SOFT_REQUIRES := PARAS_RECORD_STRUCTURE
PARAS_DEVICE_STRUCTURE_SOFT_RECORD   := structure
PARAS_DEVICE_STRUCTURE_SOFT_IMPL     := devStructureSoft
PARAS_DEVICE_STRUCTURE_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_STRUCTURE_ARRAY_SOFT_SOURCES  := DeviceSupport/DevSoftScalar.cpp
PARAS_DEVICE_STRUCTURE_ARRAY_SOFT_REQUIRES := PARAS_RECORD_STRUCTURE_ARRAY
PARAS_DEVICE_STRUCTURE_ARRAY_SOFT_RECORD   := structureArray
PARAS_DEVICE_STRUCTURE_ARRAY_SOFT_IMPL     := devStructureArraySoft
PARAS_DEVICE_STRUCTURE_ARRAY_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_NDARRAY_SOFT_SOURCES  := DeviceSupport/DevNDArraySoft.cpp
PARAS_DEVICE_NDARRAY_SOFT_REQUIRES := PARAS_RECORD_NDARRAY
PARAS_DEVICE_NDARRAY_SOFT_RECORD   := ndarray
PARAS_DEVICE_NDARRAY_SOFT_IMPL     := devNDArraySoft
PARAS_DEVICE_NDARRAY_SOFT_DTYP     := Soft Channel

PARAS_DEVICE_NDARRAY_SIM_SOURCES  := DeviceSupport/DevNDArraySim.cpp
PARAS_DEVICE_NDARRAY_SIM_REQUIRES := PARAS_RECORD_NDARRAY
PARAS_DEVICE_NDARRAY_SIM_RECORD   := ndarray
PARAS_DEVICE_NDARRAY_SIM_IMPL     := devNDArraySim
PARAS_DEVICE_NDARRAY_SIM_DTYP     := Simulation

# ---- IOC services ---------------------------------------------------------------
PARAS_SERVICE_OPTIONS := PARAS_SCANNER PARAS_SHELL

PARAS_SCANNER_SOURCES := Scanner/ScannerService.cpp Scanner/IoScanService.cpp

# The shell core is linked into the IOC; IOCCommands binds it to PARASIOC.
PARAS_SHELL_SOURCES := \
    Shell/CommandParser.cpp Shell/CommandRegistry.cpp Shell/IOCShell.cpp \
    Shell/IOCCommands.cpp \
    $(if $(filter LINUX RTEMS,$(OS)),Shell/Console/LinuxConsole.cpp) \
    $(if $(filter FREERTOS UCOS3 ZEPHYR,$(OS)),Shell/Console/FreeRTOSConsole.cpp)

# ---- Modbus TCP device support (docs/MODBUS.md) ------------------------------------
# One option per record type; all share the protocol, the connection task and
# the device support. Needs the scanner (I/O Intr on poll-block changes).
PARAS_MODBUS_SOURCES := DeviceSupport/ModbusProtocol.cpp DeviceSupport/ModbusClient.cpp DeviceSupport/DevModbus.cpp
PARAS_DEVICE_AI_MODBUS_SOURCES  := $(PARAS_MODBUS_SOURCES)
PARAS_DEVICE_AI_MODBUS_REQUIRES := PARAS_RECORD_AI PARAS_SCANNER
PARAS_DEVICE_AI_MODBUS_RECORD   := ai
PARAS_DEVICE_AI_MODBUS_IMPL     := devAiModbus
PARAS_DEVICE_AI_MODBUS_DTYP     := Modbus TCP
PARAS_DEVICE_AO_MODBUS_SOURCES  := $(PARAS_MODBUS_SOURCES)
PARAS_DEVICE_AO_MODBUS_REQUIRES := PARAS_RECORD_AO PARAS_SCANNER
PARAS_DEVICE_AO_MODBUS_RECORD   := ao
PARAS_DEVICE_AO_MODBUS_IMPL     := devAoModbus
PARAS_DEVICE_AO_MODBUS_DTYP     := Modbus TCP
PARAS_DEVICE_BI_MODBUS_SOURCES  := $(PARAS_MODBUS_SOURCES)
PARAS_DEVICE_BI_MODBUS_REQUIRES := PARAS_RECORD_BI PARAS_SCANNER
PARAS_DEVICE_BI_MODBUS_RECORD   := bi
PARAS_DEVICE_BI_MODBUS_IMPL     := devBiModbus
PARAS_DEVICE_BI_MODBUS_DTYP     := Modbus TCP
PARAS_DEVICE_BO_MODBUS_SOURCES  := $(PARAS_MODBUS_SOURCES)
PARAS_DEVICE_BO_MODBUS_REQUIRES := PARAS_RECORD_BO PARAS_SCANNER
PARAS_DEVICE_BO_MODBUS_RECORD   := bo
PARAS_DEVICE_BO_MODBUS_IMPL     := devBoModbus
PARAS_DEVICE_BO_MODBUS_DTYP     := Modbus TCP
PARAS_DEVICE_LONGIN_MODBUS_SOURCES  := $(PARAS_MODBUS_SOURCES)
PARAS_DEVICE_LONGIN_MODBUS_REQUIRES := PARAS_RECORD_LONGIN PARAS_SCANNER
PARAS_DEVICE_LONGIN_MODBUS_RECORD   := longin
PARAS_DEVICE_LONGIN_MODBUS_IMPL     := devLonginModbus
PARAS_DEVICE_LONGIN_MODBUS_DTYP     := Modbus TCP
PARAS_DEVICE_LONGOUT_MODBUS_SOURCES  := $(PARAS_MODBUS_SOURCES)
PARAS_DEVICE_LONGOUT_MODBUS_REQUIRES := PARAS_RECORD_LONGOUT PARAS_SCANNER
PARAS_DEVICE_LONGOUT_MODBUS_RECORD   := longout
PARAS_DEVICE_LONGOUT_MODBUS_IMPL     := devLongoutModbus
PARAS_DEVICE_LONGOUT_MODBUS_DTYP     := Modbus TCP
PARAS_DEVICE_MBBI_MODBUS_SOURCES  := $(PARAS_MODBUS_SOURCES)
PARAS_DEVICE_MBBI_MODBUS_REQUIRES := PARAS_RECORD_MBBI PARAS_SCANNER
PARAS_DEVICE_MBBI_MODBUS_RECORD   := mbbi
PARAS_DEVICE_MBBI_MODBUS_IMPL     := devMbbiModbus
PARAS_DEVICE_MBBI_MODBUS_DTYP     := Modbus TCP
PARAS_DEVICE_MBBO_MODBUS_SOURCES  := $(PARAS_MODBUS_SOURCES)
PARAS_DEVICE_MBBO_MODBUS_REQUIRES := PARAS_RECORD_MBBO PARAS_SCANNER
PARAS_DEVICE_MBBO_MODBUS_RECORD   := mbbo
PARAS_DEVICE_MBBO_MODBUS_IMPL     := devMbboModbus
PARAS_DEVICE_MBBO_MODBUS_DTYP     := Modbus TCP
PARAS_DEVICE_MBBI_DIRECT_MODBUS_SOURCES  := $(PARAS_MODBUS_SOURCES)
PARAS_DEVICE_MBBI_DIRECT_MODBUS_REQUIRES := PARAS_RECORD_MBBI_DIRECT PARAS_SCANNER
PARAS_DEVICE_MBBI_DIRECT_MODBUS_RECORD   := mbbiDirect
PARAS_DEVICE_MBBI_DIRECT_MODBUS_IMPL     := devMbbiDirectModbus
PARAS_DEVICE_MBBI_DIRECT_MODBUS_DTYP     := Modbus TCP
PARAS_DEVICE_MBBO_DIRECT_MODBUS_SOURCES  := $(PARAS_MODBUS_SOURCES)
PARAS_DEVICE_MBBO_DIRECT_MODBUS_REQUIRES := PARAS_RECORD_MBBO_DIRECT PARAS_SCANNER
PARAS_DEVICE_MBBO_DIRECT_MODBUS_RECORD   := mbboDirect
PARAS_DEVICE_MBBO_DIRECT_MODBUS_IMPL     := devMbboDirectModbus
PARAS_DEVICE_MBBO_DIRECT_MODBUS_DTYP     := Modbus TCP

# ---- StreamDevice (.proto) device support (docs/STREAM.md) -------------------------
# One option per record type; all share the protocol parser, the ports
# (TCP, Linux serial) and the device support. Needs the scanner (I/O Intr).
PARAS_STREAM_SOURCES := DeviceSupport/StreamParse.cpp DeviceSupport/StreamProtocol.cpp DeviceSupport/StreamFormat.cpp \
    DeviceSupport/StreamChecksum.cpp DeviceSupport/StreamPort.cpp DeviceSupport/DevStream.cpp
PARAS_DEVICE_AI_STREAM_SOURCES  := $(PARAS_STREAM_SOURCES)
PARAS_DEVICE_AI_STREAM_REQUIRES := PARAS_RECORD_AI PARAS_SCANNER
PARAS_DEVICE_AI_STREAM_RECORD   := ai
PARAS_DEVICE_AI_STREAM_IMPL     := devAiStream
PARAS_DEVICE_AI_STREAM_DTYP     := stream
PARAS_DEVICE_AO_STREAM_SOURCES  := $(PARAS_STREAM_SOURCES)
PARAS_DEVICE_AO_STREAM_REQUIRES := PARAS_RECORD_AO PARAS_SCANNER
PARAS_DEVICE_AO_STREAM_RECORD   := ao
PARAS_DEVICE_AO_STREAM_IMPL     := devAoStream
PARAS_DEVICE_AO_STREAM_DTYP     := stream
PARAS_DEVICE_BI_STREAM_SOURCES  := $(PARAS_STREAM_SOURCES)
PARAS_DEVICE_BI_STREAM_REQUIRES := PARAS_RECORD_BI PARAS_SCANNER
PARAS_DEVICE_BI_STREAM_RECORD   := bi
PARAS_DEVICE_BI_STREAM_IMPL     := devBiStream
PARAS_DEVICE_BI_STREAM_DTYP     := stream
PARAS_DEVICE_BO_STREAM_SOURCES  := $(PARAS_STREAM_SOURCES)
PARAS_DEVICE_BO_STREAM_REQUIRES := PARAS_RECORD_BO PARAS_SCANNER
PARAS_DEVICE_BO_STREAM_RECORD   := bo
PARAS_DEVICE_BO_STREAM_IMPL     := devBoStream
PARAS_DEVICE_BO_STREAM_DTYP     := stream
PARAS_DEVICE_LONGIN_STREAM_SOURCES  := $(PARAS_STREAM_SOURCES)
PARAS_DEVICE_LONGIN_STREAM_REQUIRES := PARAS_RECORD_LONGIN PARAS_SCANNER
PARAS_DEVICE_LONGIN_STREAM_RECORD   := longin
PARAS_DEVICE_LONGIN_STREAM_IMPL     := devLonginStream
PARAS_DEVICE_LONGIN_STREAM_DTYP     := stream
PARAS_DEVICE_LONGOUT_STREAM_SOURCES  := $(PARAS_STREAM_SOURCES)
PARAS_DEVICE_LONGOUT_STREAM_REQUIRES := PARAS_RECORD_LONGOUT PARAS_SCANNER
PARAS_DEVICE_LONGOUT_STREAM_RECORD   := longout
PARAS_DEVICE_LONGOUT_STREAM_IMPL     := devLongoutStream
PARAS_DEVICE_LONGOUT_STREAM_DTYP     := stream
PARAS_DEVICE_MBBI_STREAM_SOURCES  := $(PARAS_STREAM_SOURCES)
PARAS_DEVICE_MBBI_STREAM_REQUIRES := PARAS_RECORD_MBBI PARAS_SCANNER
PARAS_DEVICE_MBBI_STREAM_RECORD   := mbbi
PARAS_DEVICE_MBBI_STREAM_IMPL     := devMbbiStream
PARAS_DEVICE_MBBI_STREAM_DTYP     := stream
PARAS_DEVICE_MBBO_STREAM_SOURCES  := $(PARAS_STREAM_SOURCES)
PARAS_DEVICE_MBBO_STREAM_REQUIRES := PARAS_RECORD_MBBO PARAS_SCANNER
PARAS_DEVICE_MBBO_STREAM_RECORD   := mbbo
PARAS_DEVICE_MBBO_STREAM_IMPL     := devMbboStream
PARAS_DEVICE_MBBO_STREAM_DTYP     := stream
PARAS_DEVICE_STRINGIN_STREAM_SOURCES  := $(PARAS_STREAM_SOURCES)
PARAS_DEVICE_STRINGIN_STREAM_REQUIRES := PARAS_RECORD_STRINGIN PARAS_SCANNER
PARAS_DEVICE_STRINGIN_STREAM_RECORD   := stringin
PARAS_DEVICE_STRINGIN_STREAM_IMPL     := devStringinStream
PARAS_DEVICE_STRINGIN_STREAM_DTYP     := stream
PARAS_DEVICE_STRINGOUT_STREAM_SOURCES  := $(PARAS_STREAM_SOURCES)
PARAS_DEVICE_STRINGOUT_STREAM_REQUIRES := PARAS_RECORD_STRINGOUT PARAS_SCANNER
PARAS_DEVICE_STRINGOUT_STREAM_RECORD   := stringout
PARAS_DEVICE_STRINGOUT_STREAM_IMPL     := devStringoutStream
PARAS_DEVICE_STRINGOUT_STREAM_DTYP     := stream

# ---- LLRF controller tutorial (Demo/LLRFController/README.md) ----------------------
PARAS_LLRF_SOURCES := Demo/LLRFController/DevLLRF.cpp Demo/LLRFController/LLRFSimulator.cpp \
    Demo/LLRFController/LLRFNetDriver.cpp
PARAS_DEVICE_AI_LLRF_SOURCES  := $(PARAS_LLRF_SOURCES)
PARAS_DEVICE_AI_LLRF_REQUIRES := PARAS_RECORD_AI PARAS_SCANNER
PARAS_DEVICE_AI_LLRF_RECORD   := ai
PARAS_DEVICE_AI_LLRF_IMPL     := devAiLLRF
PARAS_DEVICE_AI_LLRF_DTYP     := LLRF
PARAS_DEVICE_AO_LLRF_SOURCES  := $(PARAS_LLRF_SOURCES)
PARAS_DEVICE_AO_LLRF_REQUIRES := PARAS_RECORD_AO PARAS_SCANNER
PARAS_DEVICE_AO_LLRF_RECORD   := ao
PARAS_DEVICE_AO_LLRF_IMPL     := devAoLLRF
PARAS_DEVICE_AO_LLRF_DTYP     := LLRF
PARAS_DEVICE_BI_LLRF_SOURCES  := $(PARAS_LLRF_SOURCES)
PARAS_DEVICE_BI_LLRF_REQUIRES := PARAS_RECORD_BI PARAS_SCANNER
PARAS_DEVICE_BI_LLRF_RECORD   := bi
PARAS_DEVICE_BI_LLRF_IMPL     := devBiLLRF
PARAS_DEVICE_BI_LLRF_DTYP     := LLRF
PARAS_DEVICE_BO_LLRF_SOURCES  := $(PARAS_LLRF_SOURCES)
PARAS_DEVICE_BO_LLRF_REQUIRES := PARAS_RECORD_BO PARAS_SCANNER
PARAS_DEVICE_BO_LLRF_RECORD   := bo
PARAS_DEVICE_BO_LLRF_IMPL     := devBoLLRF
PARAS_DEVICE_BO_LLRF_DTYP     := LLRF
PARAS_DEVICE_LONGIN_LLRF_SOURCES  := $(PARAS_LLRF_SOURCES)
PARAS_DEVICE_LONGIN_LLRF_REQUIRES := PARAS_RECORD_LONGIN PARAS_SCANNER
PARAS_DEVICE_LONGIN_LLRF_RECORD   := longin
PARAS_DEVICE_LONGIN_LLRF_IMPL     := devLonginLLRF
PARAS_DEVICE_LONGIN_LLRF_DTYP     := LLRF
PARAS_DEVICE_LONGOUT_LLRF_SOURCES  := $(PARAS_LLRF_SOURCES)
PARAS_DEVICE_LONGOUT_LLRF_REQUIRES := PARAS_RECORD_LONGOUT PARAS_SCANNER
PARAS_DEVICE_LONGOUT_LLRF_RECORD   := longout
PARAS_DEVICE_LONGOUT_LLRF_IMPL     := devLongoutLLRF
PARAS_DEVICE_LONGOUT_LLRF_DTYP     := LLRF
PARAS_DEVICE_WAVEFORM_LLRF_SOURCES  := $(PARAS_LLRF_SOURCES)
PARAS_DEVICE_WAVEFORM_LLRF_REQUIRES := PARAS_RECORD_WAVEFORM PARAS_SCANNER
PARAS_DEVICE_WAVEFORM_LLRF_RECORD   := waveform
PARAS_DEVICE_WAVEFORM_LLRF_IMPL     := devWaveformLLRF
PARAS_DEVICE_WAVEFORM_LLRF_DTYP     := LLRF
PARAS_DEVICE_NDARRAY_LLRF_SOURCES  := $(PARAS_LLRF_SOURCES)
PARAS_DEVICE_NDARRAY_LLRF_REQUIRES := PARAS_RECORD_NDARRAY PARAS_SCANNER
PARAS_DEVICE_NDARRAY_LLRF_RECORD   := ndarray
PARAS_DEVICE_NDARRAY_LLRF_IMPL     := devNDArrayLLRF
PARAS_DEVICE_NDARRAY_LLRF_DTYP     := LLRF

PARAS_DEVICE_AI_DRIVER_SOURCES  := Driver/DevDriver.cpp
PARAS_DEVICE_AI_DRIVER_REQUIRES := PARAS_RECORD_AI PARAS_DRIVER PARAS_SCANNER
PARAS_DEVICE_AI_DRIVER_RECORD   := ai
PARAS_DEVICE_AI_DRIVER_IMPL     := devAiDriver
PARAS_DEVICE_AI_DRIVER_DTYP     := Driver
PARAS_DEVICE_AO_DRIVER_SOURCES  := Driver/DevDriver.cpp
PARAS_DEVICE_AO_DRIVER_REQUIRES := PARAS_RECORD_AO PARAS_DRIVER PARAS_SCANNER
PARAS_DEVICE_AO_DRIVER_RECORD   := ao
PARAS_DEVICE_AO_DRIVER_IMPL     := devAoDriver
PARAS_DEVICE_AO_DRIVER_DTYP     := Driver
PARAS_DEVICE_BI_DRIVER_SOURCES  := Driver/DevDriver.cpp
PARAS_DEVICE_BI_DRIVER_REQUIRES := PARAS_RECORD_BI PARAS_DRIVER PARAS_SCANNER
PARAS_DEVICE_BI_DRIVER_RECORD   := bi
PARAS_DEVICE_BI_DRIVER_IMPL     := devBiDriver
PARAS_DEVICE_BI_DRIVER_DTYP     := Driver
PARAS_DEVICE_BO_DRIVER_SOURCES  := Driver/DevDriver.cpp
PARAS_DEVICE_BO_DRIVER_REQUIRES := PARAS_RECORD_BO PARAS_DRIVER PARAS_SCANNER
PARAS_DEVICE_BO_DRIVER_RECORD   := bo
PARAS_DEVICE_BO_DRIVER_IMPL     := devBoDriver
PARAS_DEVICE_BO_DRIVER_DTYP     := Driver
PARAS_DEVICE_LONGIN_DRIVER_SOURCES  := Driver/DevDriver.cpp
PARAS_DEVICE_LONGIN_DRIVER_REQUIRES := PARAS_RECORD_LONGIN PARAS_DRIVER PARAS_SCANNER
PARAS_DEVICE_LONGIN_DRIVER_RECORD   := longin
PARAS_DEVICE_LONGIN_DRIVER_IMPL     := devLonginDriver
PARAS_DEVICE_LONGIN_DRIVER_DTYP     := Driver
PARAS_DEVICE_LONGOUT_DRIVER_SOURCES  := Driver/DevDriver.cpp
PARAS_DEVICE_LONGOUT_DRIVER_REQUIRES := PARAS_RECORD_LONGOUT PARAS_DRIVER PARAS_SCANNER
PARAS_DEVICE_LONGOUT_DRIVER_RECORD   := longout
PARAS_DEVICE_LONGOUT_DRIVER_IMPL     := devLongoutDriver
PARAS_DEVICE_LONGOUT_DRIVER_DTYP     := Driver
PARAS_DEVICE_MBBI_DRIVER_SOURCES  := Driver/DevDriver.cpp
PARAS_DEVICE_MBBI_DRIVER_REQUIRES := PARAS_RECORD_MBBI PARAS_DRIVER PARAS_SCANNER
PARAS_DEVICE_MBBI_DRIVER_RECORD   := mbbi
PARAS_DEVICE_MBBI_DRIVER_IMPL     := devMbbiDriver
PARAS_DEVICE_MBBI_DRIVER_DTYP     := Driver
PARAS_DEVICE_MBBO_DRIVER_SOURCES  := Driver/DevDriver.cpp
PARAS_DEVICE_MBBO_DRIVER_REQUIRES := PARAS_RECORD_MBBO PARAS_DRIVER PARAS_SCANNER
PARAS_DEVICE_MBBO_DRIVER_RECORD   := mbbo
PARAS_DEVICE_MBBO_DRIVER_IMPL     := devMbboDriver
PARAS_DEVICE_MBBO_DRIVER_DTYP     := Driver
PARAS_DEVICE_STRINGIN_DRIVER_SOURCES  := Driver/DevDriver.cpp
PARAS_DEVICE_STRINGIN_DRIVER_REQUIRES := PARAS_RECORD_STRINGIN PARAS_DRIVER PARAS_SCANNER
PARAS_DEVICE_STRINGIN_DRIVER_RECORD   := stringin
PARAS_DEVICE_STRINGIN_DRIVER_IMPL     := devStringinDriver
PARAS_DEVICE_STRINGIN_DRIVER_DTYP     := Driver
PARAS_DEVICE_STRINGOUT_DRIVER_SOURCES  := Driver/DevDriver.cpp
PARAS_DEVICE_STRINGOUT_DRIVER_REQUIRES := PARAS_RECORD_STRINGOUT PARAS_DRIVER PARAS_SCANNER
PARAS_DEVICE_STRINGOUT_DRIVER_RECORD   := stringout
PARAS_DEVICE_STRINGOUT_DRIVER_IMPL     := devStringoutDriver
PARAS_DEVICE_STRINGOUT_DRIVER_DTYP     := Driver
PARAS_DEVICE_WAVEFORM_DRIVER_SOURCES  := Driver/DevDriver.cpp
PARAS_DEVICE_WAVEFORM_DRIVER_REQUIRES := PARAS_RECORD_WAVEFORM PARAS_DRIVER PARAS_SCANNER
PARAS_DEVICE_WAVEFORM_DRIVER_RECORD   := waveform
PARAS_DEVICE_WAVEFORM_DRIVER_IMPL     := devWaveformDriver
PARAS_DEVICE_WAVEFORM_DRIVER_DTYP     := Driver
PARAS_DEVICE_AAO_DRIVER_SOURCES  := Driver/DevDriver.cpp
PARAS_DEVICE_AAO_DRIVER_REQUIRES := PARAS_RECORD_AAO PARAS_DRIVER PARAS_SCANNER
PARAS_DEVICE_AAO_DRIVER_RECORD   := aao
PARAS_DEVICE_AAO_DRIVER_IMPL     := devAaoDriver
PARAS_DEVICE_AAO_DRIVER_DTYP     := Driver

# ---- HAL and driver support (docs/HAL.md) ------------------------------------------
# PARAS_HAL      board files and the hardware access API, with one backend:
#                  sim     OS=LINUX: devices are software models
#                  zynqmp  OS=FREERTOS FREERTOS_PORT=ZYNQMP: MMIO, GIC, caches
#                Other targets have no backend yet: the options below are
#                silently left out there (as the TCP clients are).
# PARAS_DRIVER   paras::Driver (parameters for records) + DTYP "Driver"
# PARAS_DRIVER_AXIDMA  Xilinx AXI DMA 7.1 engine, driver "axidma-loopback"
#                (and its sim model "axi-dma-loopback" in sim builds)
# PARAS_DRIVER_LLRF  ZCU216 LLRF clocks: CLK104 (LMK04828, 2x LMX2594 over
#                I2C/SPI) and the clock manager, driver "llrf-clock" (and the
#                sim model "clk104" in sim builds); plans: Driver/llrf_plans.h
PARAS_HAL_BACKEND := $(if $(filter LINUX,$(OS)),sim,$(if $(and $(filter FREERTOS,$(OS)),$(filter ZYNQMP,$(FREERTOS_PORT))),zynqmp))
PARAS_DRIVER_OPTIONS := PARAS_HAL PARAS_DRIVER PARAS_DRIVER_AXIDMA PARAS_DRIVER_LLRF
PARAS_HAL_SOURCES := Hal/HalBoard.cpp $(if $(filter sim,$(PARAS_HAL_BACKEND)),Hal/HalSim.cpp) \
    $(if $(filter zynqmp,$(PARAS_HAL_BACKEND)),Hal/HalZynqMP.cpp)
PARAS_DRIVER_SOURCES := Driver/Driver.cpp Driver/DriverBuiltins.cpp
PARAS_DRIVER_REQUIRES := PARAS_HAL
PARAS_DRIVER_AXIDMA_SOURCES := Driver/AxiDma.cpp $(if $(filter sim,$(PARAS_HAL_BACKEND)),Driver/AxiDmaSim.cpp)
PARAS_DRIVER_AXIDMA_REQUIRES := PARAS_DRIVER
PARAS_DRIVER_LLRF_SOURCES := Driver/Clk104.cpp Driver/LlrfClock.cpp $(if $(filter sim,$(PARAS_HAL_BACKEND)),Driver/Clk104Sim.cpp)
PARAS_DRIVER_LLRF_REQUIRES := PARAS_DRIVER
# Every option that needs a HAL backend (menuconfig marks them).
PARAS_HAL_ONLY_OPTIONS := PARAS_HAL PARAS_DRIVER PARAS_DRIVER_AXIDMA PARAS_DRIVER_LLRF PARAS_DEVICE_AI_DRIVER PARAS_DEVICE_AO_DRIVER PARAS_DEVICE_BI_DRIVER PARAS_DEVICE_BO_DRIVER PARAS_DEVICE_LONGIN_DRIVER PARAS_DEVICE_LONGOUT_DRIVER PARAS_DEVICE_MBBI_DRIVER PARAS_DEVICE_MBBO_DRIVER PARAS_DEVICE_STRINGIN_DRIVER PARAS_DEVICE_STRINGOUT_DRIVER PARAS_DEVICE_WAVEFORM_DRIVER PARAS_DEVICE_AAO_DRIVER
ifeq ($(PARAS_HAL_BACKEND),)
$(foreach o,$(PARAS_HAL_ONLY_OPTIONS),$(eval override $(o) := n))
endif

# ---- Clients and tools -------------------------------------------------------------
# Host programs (Linux): the client library and the command-line tools. Their
# sources are listed in the Makefile (CLIENT_CPP_SOURCES, CLIENT_TOOLS_SOURCES).
PARAS_CLIENT_OPTIONS := PARAS_CLIENT PARAS_CLIENT_TOOLS
PARAS_CLIENT_TOOLS_REQUIRES := PARAS_CLIENT

PARAS_ALL_OPTIONS := $(PARAS_PROTOCOL_OPTIONS) $(PARAS_SECURITY_OPTIONS) $(PARAS_RECORD_OPTIONS) $(PARAS_DEVICE_OPTIONS) $(PARAS_SERVICE_OPTIONS) \
                     $(PARAS_DRIVER_OPTIONS) \
                     $(PARAS_CLIENT_OPTIONS)

# ---- Validation -------------------------------------------------------------------
paras_on = $(filter y,$(strip $($(1))))

$(foreach o,$(PARAS_ALL_OPTIONS),\
    $(if $(filter y n,$(strip $($(o)))),,\
        $(error $(o) must be y or n (got '$(strip $($(o)))'))))

$(foreach o,$(PARAS_SECURITY_OPTIONS) $(PARAS_DEVICE_OPTIONS) $(PARAS_CLIENT_OPTIONS) $(PARAS_DRIVER_OPTIONS),\
    $(if $(call paras_on,$(o)),\
        $(foreach r,$($(o)_REQUIRES),\
            $(if $(call paras_on,$(r)),,\
                $(error $(o)=y requires $(r)=y)))))

# At least one protocol. Both together build CAPVAServerDemo.
$(if $(or $(call paras_on,PARAS_PROTO_PVA),$(call paras_on,PARAS_PROTO_CA)),,\
    $(error Select at least one protocol: PARAS_PROTO_PVA=y or PARAS_PROTO_CA=y))

# Records whose value is a pvData structure (NTNDArray, generic structures and
# structure arrays) and their device supports have no Channel Access form:
# they are served by PVA only, so they need PARAS_PROTO_PVA=y. In an image with
# both protocols, CA does not serve them (searches for them get no answer).
PARAS_PVA_ONLY_OPTIONS := \
    PARAS_RECORD_STRUCTURE PARAS_RECORD_STRUCTURE_ARRAY PARAS_RECORD_NDARRAY \
    PARAS_DEVICE_STRUCTURE_SOFT PARAS_DEVICE_STRUCTURE_ARRAY_SOFT \
    PARAS_DEVICE_NDARRAY_SOFT PARAS_DEVICE_NDARRAY_SIM \
    PARAS_DEVICE_NDARRAY_LLRF
$(if $(call paras_on,PARAS_PROTO_PVA),,\
    $(foreach o,$(PARAS_PVA_ONLY_OPTIONS),$(if $(call paras_on,$(o)),\
        $(error $(o)=y needs PARAS_PROTO_PVA=y: structure and NTNDArray records are served by PVA only (set $(o)=n for a CA-only image)))))

# Options that use Linux kernel interfaces (poll(), pthreads, kernel modules).
# (A list, so that tools such as menuconfig read the same rule.) The kernel
# module tutorials, which had such options, are Apps in paras-tutorials.
PARAS_LINUX_ONLY_OPTIONS :=
# SPVA with OpenSSL is Linux only; an RTOS uses Mbed TLS.
$(if $(and $(call paras_on,PARAS_PROTO_SPVA),$(filter-out LINUX,$(OS)),$(filter openssl,$(PARAS_TLS_BACKEND))),\
    $(error PARAS_PROTO_SPVA=y on $(OS) needs PARAS_TLS_BACKEND=mbedtls))
$(foreach o,$(PARAS_LINUX_ONLY_OPTIONS),\
    $(if $(and $(call paras_on,$(o)),$(filter-out LINUX,$(OS))),\
        $(error $(o)=y is only supported with OS=LINUX)))

# Host programs: built with OS=LINUX, silently not built for an RTOS image
# (so the defaults need no change per OS). menuconfig shows them as Linux only.
PARAS_HOST_ONLY_OPTIONS := PARAS_CLIENT PARAS_CLIENT_TOOLS

# Device supports that open TCP connections to devices (OSAL connect()): built
# with OS=LINUX, silently left out of an RTOS image until they are tested
# there. FreeRTOS+TCP has connect() (OSALSocketFreeRTOS.cpp, used by the LLRF
# network driver) but Stream and Modbus were not run on a board yet:
# PARAS_TCP_CLIENT_RTOS=y keeps them in a FreeRTOS image (experimental).
# uC/OS-III (simulator sockets) has no connect(); RTEMS has the POSIX code
# but was not run. menuconfig shows them as Linux only.
PARAS_TCP_CLIENT_OPTIONS := PARAS_DEVICE_AI_STREAM PARAS_DEVICE_AO_STREAM PARAS_DEVICE_BI_STREAM PARAS_DEVICE_BO_STREAM PARAS_DEVICE_LONGIN_STREAM PARAS_DEVICE_LONGOUT_STREAM PARAS_DEVICE_MBBI_STREAM PARAS_DEVICE_MBBO_STREAM PARAS_DEVICE_STRINGIN_STREAM PARAS_DEVICE_STRINGOUT_STREAM PARAS_DEVICE_AI_MODBUS PARAS_DEVICE_AO_MODBUS PARAS_DEVICE_BI_MODBUS PARAS_DEVICE_BO_MODBUS PARAS_DEVICE_LONGIN_MODBUS PARAS_DEVICE_LONGOUT_MODBUS PARAS_DEVICE_MBBI_MODBUS PARAS_DEVICE_MBBO_MODBUS PARAS_DEVICE_MBBI_DIRECT_MODBUS PARAS_DEVICE_MBBO_DIRECT_MODBUS
PARAS_TCP_CLIENT_RTOS ?= n
ifneq ($(OS),LINUX)
ifneq ($(OS)-$(PARAS_TCP_CLIENT_RTOS),FREERTOS-y)
$(foreach o,$(PARAS_TCP_CLIENT_OPTIONS),$(eval override $(o) := n))
endif
endif

# ---- Selection --------------------------------------------------------------------
PARAS_SELECTED_OPTIONS := $(foreach o,$(PARAS_ALL_OPTIONS),$(if $(call paras_on,$(o)),$(o)))

# $(sort) also removes duplicates, since several components share a source.
PARAS_SELECTED_SOURCES := $(sort $(foreach o,$(PARAS_SELECTED_OPTIONS),$($(o)_SOURCES)))

# ---- Generated files ----------------------------------------------------------------
# Both files are rewritten only when their content changes, so an unchanged
# configuration never triggers a rebuild.
PARAS_GENERATED_DIR := $(BUILD_DIR)/generated
# ---- Version --------------------------------------------------------------------
# One source of truth: the VERSION file at the top of the tree (MAJOR.MINOR.PATCH,
# see docs/RELEASING.md). Compiled into every IOC (PARAS_VERSION and the shell's
# `version` command).
PARAS_VERSION := $(strip $(shell cat VERSION 2>/dev/null))
PARAS_VERSION_PARTS := $(subst ., ,$(PARAS_VERSION))
$(if $(filter 3,$(words $(PARAS_VERSION_PARTS))),,\
    $(error VERSION must hold MAJOR.MINOR.PATCH (got '$(PARAS_VERSION)')))
PARAS_PROTOCOLS_TEXT := $(strip $(if $(call paras_on,PARAS_PROTO_PVA),PVA) $(if $(call paras_on,PARAS_PROTO_SPVA),SPVA) $(if $(call paras_on,PARAS_PROTO_CA),CA))

PARAS_CONFIG_HEADER := $(PARAS_GENERATED_DIR)/paras_config.h
PARAS_GENERATED_DBD := $(BUILD_DIR)/parasSupport.dbd

paras_bit = $(if $(call paras_on,$(1)),1,0)

$(PARAS_CONFIG_HEADER): FORCE
	@mkdir -p $(dir $@)
	@{ \
	  echo '/* Generated by config/components.mk. Do not edit; change the PARAS configuration instead. */'; \
	  echo '#ifndef PARAS_CONFIG_H'; \
	  echo '#define PARAS_CONFIG_H'; \
	  $(foreach o,$(PARAS_ALL_OPTIONS),echo '#define $(o) $(call paras_bit,$(o))';) \
	  echo '#define PARAS_VERSION "$(PARAS_VERSION)"'; \
	  echo '#define PARAS_VERSION_MAJOR $(word 1,$(PARAS_VERSION_PARTS))'; \
	  echo '#define PARAS_VERSION_MINOR $(word 2,$(PARAS_VERSION_PARTS))'; \
	  echo '#define PARAS_VERSION_PATCH $(word 3,$(PARAS_VERSION_PARTS))'; \
	  echo '#define PARAS_VERSION_TEXT "$(PARAS_VERSION) (protocols: $(PARAS_PROTOCOLS_TEXT))"'; \
	  echo '#define PARAS_DEFAULT_DBD "$(PARAS_GENERATED_DBD)"'; \
	  echo '#endif'; \
	} > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; echo " GEN $@"; fi

$(PARAS_GENERATED_DBD): FORCE
	@mkdir -p $(dir $@)
	@{ \
	  echo '# Generated by config/components.mk. Do not edit; change the PARAS configuration instead.'; \
	  echo '# One device() line per selected device-support component.'; \
	  $(foreach o,$(PARAS_DEVICE_OPTIONS),$(if $(call paras_on,$(o)),\
	      printf 'device(%s, CONSTANT, %s, "%s")\n' '$($(o)_RECORD)' '$($(o)_IMPL)' '$($(o)_DTYP)';)) \
	} > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; echo " GEN $@"; fi

.PHONY: FORCE showconfig
FORCE:

showconfig:
	@echo "PARAS configuration ($(PARAS_CONFIG)), OS=$(OS):"
	@$(foreach o,$(PARAS_ALL_OPTIONS),printf '  %-36s %s\n' '$(o)' '$(strip $($(o)))';)
