# SPDX-License-Identifier: LicenseRef-PARAS
# ============================================================================
# make help: how to build and run PARAS (included at the end of the Makefile)
#
#   make help              overview and the topic list
#   make help-<topic>      one topic: platforms configs devices records db
#                          examples tools qt sim hal framework zynqmp tests
#   make help-all          every topic
#
# The device and record tables are generated from config/components.mk, so
# they always match this tree; y/n is the value for the current command line
# (OS, PARAS_CONFIG, .config, option overrides).
# Help text only: nothing here builds anything.
# ============================================================================

HELP_TOPICS := platforms configs devices records db examples tools qt sim hal framework zynqmp tests

define PARAS_HELP_MAIN
PARAS $(PARAS_VERSION) - Particle Accelerator Real-time Automation System
EPICS-style IOC (pvAccess + Channel Access) for Linux, FreeRTOS, uC/OS-III, RTEMS, Zephyr.

Now: OS=$(OS)$(if $(filter FREERTOS,$(OS)), FREERTOS_PORT=$(FREERTOS_PORT))  BUILD_DIR=$(BUILD_DIR)  config=$(if $(PARAS_CONFIG),$(PARAS_CONFIG),config/paras.config)

Most used
  make OS=LINUX                                   IOCs, client tools, simulators (build/LINUX)
  make OS=LINUX PARAS_CONFIG=config/ca_pva.config the same with Channel Access + pvAccess
  make OS=LINUX test                              the test suite for the selected configuration
  make OS=LINUX menuconfig                        choose records, device support, services
  tools/makeApp.py -t ioc myioc ../myioc         new IOC TOP (configure/RELEASE: PARAS, paras-thirdparty)
  make install-base INSTALL_LOCATION=/opt/paras/<v>  installed PARAS: TOPs link against it, no compile
  make -C ../myioc OS=FREERTOS BOARD=BZ10V2  platform + base + IOC image + BOOT.BIN (make help-zynqmp)

Run an IOC (Linux)
  ./build/LINUX/CAPVAServerDemo my.db build/LINUX/parasSupport.dbd
  ./build/LINUX/paras-ioc [-b board.hal] [-m "P=X:"] my.db      framework IOC (docs/FRAMEWORK.md)

Topics:  make help-<topic>
  platforms   Linux, FreeRTOS (POSIX, ZynqMP), uC/OS-III, RTEMS, Zephyr: build lines
  configs     configuration presets, menuconfig, single-option overrides
  devices     every device support (DTYP) and whether it is in this build
  records     every record type and whether it is in this build
  db          the databases in this tree and how to run each
  examples    demos and examples: LLRF, stream, Modbus, IRQ/DMA tutorials ...
  tools       client tools (paras-pvget ...), device simulators
  qt          Qt GUIs (paras-apps): build, run against a soft IOC, deploy
  sim         digital twin: the paras-sim package (Model Runner + OPAL)
  hal         HAL, drivers, DTYP "Driver", AXI DMA, driver bring-up tests
  framework   libparas-framework, make install, external support apps
  zynqmp      BZ10V2 board: platform, FSBL, BOOT.BIN, driver test, IOC
  tests       test targets
  all         everything above (make help-all)

Other targets: showconfig check-config check-configs defconfig clean rebuild
               info version dist install uninstall coverage
endef

define PARAS_HELP_PLATFORMS
PLATFORMS (OS=..., default LINUX)                            build directory
  Linux               make OS=LINUX                           build/LINUX
  FreeRTOS POSIX sim  make OS=FREERTOS FREERTOS_ROOT=/path/to/FreeRTOS
                                                              build/FREERTOS
  FreeRTOS ZynqMP     from an App TOP: make OS=FREERTOS BOARD=BZ10V2|ZCU216|QEMU
                                                              bin/<target>/<ioc>[.boot/BOOT.BIN]
                      base's demos: make OS=FREERTOS BOARD=BZ10V2 PARAS_THIRDPARTY=<paras-thirdparty>
                                                              build/FREERTOS_ZYNQMP_BZ10V2 (make help-zynqmp)
  uC/OS-III sim       make OS=UCOS3 UCOS_ROOT=/path/to/uCOS-III-Simulator
                                                              build/UCOS3
  RTEMS 7             make OS=RTEMS RTEMS_PREFIX=$$HOME/rtems/7 RTEMS_BSP=zynqmp_qemu \\
                           RTEMS_ROOTFS_DB=tests/db/paras_all_records.db
                                                              build/RTEMS (docs/RTEMS_GUIDE.md)
  Zephyr              west build -b native_sim Demo/PVAServerDemo/zephyr
                        (or -b qemu_cortex_a53; -- -DPARAS_CONFIG=... -DPARAS_DB=...)
                                                              build/ (OSAL/Zephyr/README_ZEPHYR.md)
  Zephyr BZ10V2       west build -b bz10v2 Demo/PVAServerDemo/zephyr   (or -b bz10v2_qemu)
                      <paras-thirdparty>/zephyr/scripts/make-bootbin.sh | run-qemu.sh
                                                              build/BOOT.BIN (paras-thirdparty zephyr/README.md)

  Any build: PARAS_CONFIG=config/<preset>.config  BUILD_DIR=build/<name>  (keep builds apart)

Programs (Linux names; RTOS images contain one of them)
  CAPVAServerDemo   IOC, CA + PVA, shell          (PARAS_CONFIG=config/ca_pva.config)
  PVAServerDemo     IOC, PVA only, shell          (default config)
  CAServerDemo      IOC, CA only                  (PARAS_CONFIG=config/ca.config)
  PARASIOCTest      IOC core test, no shell
  paras-ioc         framework IOC: -b board.hal -d x.dbd -m macros db...

Single targets: make OS=LINUX capvaserver | pvaserver | caserver | parasioc | framework
                client-tools | client-lib | modbus-server | danfysik-sim | device-sim
endef

define PARAS_HELP_CONFIGS
CONFIGURATION (docs/BUILD_CONFIGURATION.md)
  Presets (PARAS_CONFIG=...):
    config/paras.config    default: PVA, all records and device support, HAL + drivers
    config/pva.config      pvAccess only
    config/ca.config       Channel Access only
    config/ca_pva.config   both protocols (GUIs, CA clients, paras-sim)
    config/minimal.config  small IOC: core records, soft device support, no HAL

  make OS=LINUX menuconfig                 interactive, writes .config (used by later builds)
  make OS=LINUX defconfig PRESET=config/ca.config     .config without the menu
  make OS=LINUX showconfig                 every option and its value now
  make OS=LINUX check-config               validate the selection
  make OS=LINUX check-configs              build-check all presets (+ HAL/OSAL checks)

  One option on the command line overrides the file:
    make OS=LINUX PARAS_RECORD_WAVEFORM=n PARAS_DEVICE_WAVEFORM_SOFT=n
    make OS=LINUX PARAS_CONFIG=config/ca_pva.config PARAS_DRIVER_AXIDMA=n
  Options needing another option say so (make check-config); options that a
  target cannot have (TCP clients on RTOS, HAL without a backend) are left out.
endef

define PARAS_HELP_DB
DATABASES IN THIS TREE (Linux: run with PARAS built for Linux; .dbd = build/LINUX/parasSupport.dbd)
  IOC="./build/LINUX/CAPVAServerDemo"   DBD=build/LINUX/parasSupport.dbd

  Getting started
    Demo/PVAServerDemo/db/test.db, test_extended.db   $$IOC Demo/PVAServerDemo/db/test.db $$DBD   soft records, calc, waveform
    Demo/db/paras_ioc_test.db               $$IOC Demo/db/paras_ioc_test.db $$DBD   (default demo/ZynqMP image db)
    tests/db/paras_all_records.db              every record type (default RTEMS image db)
  LLRF (Demo/LLRFController, README*.md)
    Demo/LLRFController/db/llrf_controller_soft.db   soft LLRF (RFControlOperator GUI)
    Demo/LLRFController/db/llrf_controller.db        DTYP LLRF, simulated FPGA in the IOC
    Demo/LLRFController/db/llrf_controller_net.db    LLRF over the network (README_NET.md)
  Devices
    Demo/StreamExample/db/danfysik.db          stream, needs: paras-danfysik-sim --port 4001 &
                                            and STREAM_PROTOCOL_PATH=Demo/StreamExample
    Demo/ModbusExample/db/modbus_example.db    Modbus TCP, needs: paras-modbus-server --port 5020 &
    Demo/KeypadSteering/db/sys9100_paras.db    keypad steering (Demo/KeypadSteering/README.md)
    Demo/db/steerers.db                     SteererPanel GUI soft steerers
  Tutorials with Linux kernel modules: the paras-tutorials TOP (IrqTutorialApp, DmaTutorialApp)
  HAL and drivers
    examples/hal/bz10v2-axidma/db/axidma.db    paras-ioc -b board-sim.hal -m "P=BZ10:DMA:,DRV=dma0" db/axidma.db
  Framework examples
    examples/framework/linac-ioc/db/linac.db   examples/framework/README.md
    examples/framework/psu-support-app/psuSupport/db/psu.db
  GUIs: in the paras-apps package (make help-qt), e.g.
    <paras-apps>/sims                    one TOP, one simulator IOC per GUI (sims/README.md)
  Simulation twin: the paras-sim package (make help-sim)
  Tests (used by make test): tests/db/*.db

  On the board the database goes into the image:
    make ... ZYNQMP_ROOTFS_DB=<file.db> [ZYNQMP_ROOTFS_MACROS="P=X:,R=Y"] [ZYNQMP_ROOTFS_BOARD=board.hal]
endef

define PARAS_HELP_EXAMPLES
DEMOS AND EXAMPLES (each directory has a README.md)
  Demo/LLRFController    LLRF device support (soft, simulated FPGA, network)
       ./build/LINUX/CAPVAServerDemo Demo/LLRFController/db/llrf_controller.db build/LINUX/parasSupport.dbd
  Demo/StreamExample     stream device support (StreamDevice-style .proto), Danfysik supply
       ./build/LINUX/paras-danfysik-sim --port 4001 &
       STREAM_PROTOCOL_PATH=Demo/StreamExample ./build/LINUX/CAPVAServerDemo \\
           Demo/StreamExample/db/danfysik.db build/LINUX/parasSupport.dbd
  Demo/ModbusExample     Modbus TCP device support (docs/MODBUS.md)
       ./build/LINUX/paras-modbus-server --port 5020 &
       ./build/LINUX/CAPVAServerDemo Demo/ModbusExample/db/modbus_example.db build/LINUX/parasSupport.dbd
  Demo/KeypadSteering    two-key steering with a group PV; make OS=LINUX test-keypad-steering
  examples/framework     external IOC and support app on libparas-framework (make help-framework)
  examples/hal           AXI DMA driver: board files, db, dma_test.cpp (make help-hal)
endef

define PARAS_HELP_TOOLS
CLIENT TOOLS (build/LINUX, make OS=LINUX client-tools; docs/PVA_CLIENT_TOOLS.md, docs/CLIENT.md)
  pvAccess:  paras-pvget  paras-pvput  paras-pvmonitor  paras-pvinfo  paras-pvcall
  CA:        paras-caget  paras-caput  paras-camonitor  paras-cainfo
  e.g.       ./build/LINUX/paras-pvget TEST:AI1   ./build/LINUX/paras-pvput TEST:AO1 3.5
  Server search: EPICS_PVA_ADDR_LIST / EPICS_CA_ADDR_LIST (+ _AUTO_ADDR_LIST=NO), as EPICS
  lib/LINUX/libparas-client.a: the C++ client library (paras-apps links it; make client-lib
  still makes build/<OS>/libParasClient.a for older users)

DEVICE SIMULATORS (for the device-support demos and tests)
  paras-danfysik-sim  [--port 4001] [--bind 127.0.0.1] [--slew ppm/s]     Danfysik power supply
  paras-device-sim                                                       generic stream device (keypad)
  paras-modbus-server [--port N] [--size N] [--set IR:0=3.25:FLOAT32:CDAB] [--ramp IR:10:200]

APPLICATIONS (docs/APPS.md): own projects (TOPs) built on lib/<OS>
  paras-gateway   the PARAS gateway IOC (aliases of board PVs over SPVA)
  paras-archiver  the data archiver, retrieval CLI/service, MASAR tools
  paras-apps      the Qt GUIs (LlrfControl, RFControl, RunManager, ...; make help-qt)
  tools/makeApp.py -t ioc NAME TOP    a new TOP / App

SHELL (every IOC with PARAS_SHELL; "help" lists them): dbl, dbpr <rec> [level], dbgf, dbgrep,
  dbtr, dbior [driver], pvlist, pvinfo, timeShow, version; on FreeRTOS also netstat, memstat, tasks
endef

define PARAS_HELP_QT
QT GUIs: the paras-apps package (since PARAS 5.7.0; before, tools/ParasQt here)
  LlrfControl, RFControl, RFControlOperator, RunManager, LlrfPanel, SteererPanel,
  TIFRLinac, MasarViewer and the ParasQt libraries, released on their own.
  1. this PARAS, built for Linux:   make OS=LINUX     (lib/LINUX, include/, cfg/LINUX.mk)
  2. in paras-apps:
       configure/RELEASE.pri: PARAS = <this tree or an install>
       mkdir -p build && cd build && qmake ../paras-apps.pro && make -j$$(nproc)
       ../bin/LlrfControl    (programs in bin/, ParasQt libraries in lib/)
  3. soft IOCs to try them: <paras-apps>/Apps/LlrfControl/demo, Apps/RunManager/demo,
     Apps/TIFRLinac/sim; each application's README says how
  4. against the board: in the GUI's terminal
       export EPICS_PVA_ADDR_LIST=192.168.1.10 EPICS_PVA_AUTO_ADDR_LIST=NO
       export EPICS_CA_ADDR_LIST=192.168.1.10  EPICS_CA_AUTO_ADDR_LIST=NO
  Machines without Qt: <paras-apps>/tools/deploy.sh bundles the programs with the
  Qt libraries and plugins they use (paras-apps README.md).
endef

define PARAS_HELP_SIM
DIGITAL TWIN: the paras-sim package (since PARAS 5.10.0; before, Sim/ here)
  A PARAS twin IOC serves the simulation PVs; the Model Runner (Python) runs OPAL-T or a mock
  engine. paras-sim builds on this PARAS (built with CA) and has its own README and tests:
  1. make OS=LINUX PARAS_CONFIG=config/ca_pva.config        (here; or the TOPs do it)
  2. in paras-sim:   python3 make_sim_db.py beamlines/<beamline>/<beamline>.json > twin.db
  3. IOC:            $$PARAS/bin/LINUX/CAPVAServerDemo twin.db $$PARAS/dbd/parasSupport.dbd
  4. runner:         python3 -m sim_runner --beamline beamlines/<beamline>/<beamline>.json --backend paras
  Tests:             make test PARAS=<this PARAS>    (HDF5 test files: git lfs pull)
endef

define PARAS_HELP_HAL
HAL AND DRIVERS (docs/HAL.md)
  Board file -> hal::Region/Interrupt/Event/DmaBuffer -> paras::Driver -> records DTYP "Driver"
  Backends: sim (OS=LINUX, device models)  zynqmp (FreeRTOS ZynqMP: MMIO, GIC, caches)

  AXI DMA loopback on the PC (sim):
    make OS=LINUX
    cd examples/hal/bz10v2-axidma
    ../../../build/LINUX/paras-ioc -b board-sim.hal -m "P=BZ10:DMA:,DRV=dma0" db/axidma.db
    ../../../build/LINUX/paras-pvput BZ10:DMA:START 1
    ../../../build/LINUX/paras-pvget BZ10:DMA:TRANSFERS BZ10:DMA:DATA_ERRORS BZ10:DMA:STATUS
    faults: sim.fault = decerr | corrupt | stall | noirq [:count] in board-sim.hal
  Any Linux IOC: PARAS_BOARD=board.hal ./build/LINUX/CAPVAServerDemo x.db build/LINUX/parasSupport.dbd

  Driver bring-up program (no IOC), docs/HAL.md section 7:
    PC      make OS=LINUX test-drvtest      (examples/hal/bz10v2-axidma/dma_test.cpp on the sim)
    board   make OS=FREERTOS BOARD=BZ10V2 \\
                 ZYNQMP_TEST_SRC=examples/hal/bz10v2-axidma/dma_test.cpp \\
                 ZYNQMP_ROOTFS_BOARD=examples/hal/bz10v2-axidma/board.hal zynqmp-test
            (ZYNQMP_TEST_PRIORITY=1..31, default 25; BOOT.BIN: make help-zynqmp)
  Options: PARAS_HAL PARAS_DRIVER PARAS_DRIVER_AXIDMA PARAS_DEVICE_<REC>_DRIVER
  Tests:   make test-hal  test-hal-ioc  test-drvtest  check-hal
endef

define PARAS_HELP_FRAMEWORK
FRAMEWORK (docs/FRAMEWORK.md, examples/framework/README.md)
  make OS=LINUX PARAS_CONFIG=config/ca_pva.config framework     libparas-framework.a + paras-ioc
  make OS=LINUX PARAS_CONFIG=config/ca_pva.config install PREFIX=$$HOME/paras
       -> lib/libparas-framework.a, include/paras/..., bin/paras-ioc, lib/pkgconfig/paras-framework.pc
  External app:  export PKG_CONFIG_PATH=$$HOME/paras/lib/pkgconfig
                 g++ app.cpp $$(pkg-config --cflags --libs paras-framework) -o app
  paras-ioc [-b board.hal] [-d x.dbd]... [-m "P=..,R=.."] [--no-shell] db...
  Examples: examples/framework/sinegen-module, linac-ioc, psu-support-app
  Test:     make OS=LINUX PARAS_CONFIG=config/ca_pva.config test-framework
  make uninstall PREFIX=...
endef

define PARAS_HELP_ZYNQMP
BZ10V2 BOARD (FreeRTOS ZynqMP, no Vitis; docs/FREERTOS_ZYNQMP_GUIDE.md)
  Needs: aarch64-none-elf-gcc on PATH, cmake, paras-thirdparty (its make fetches the
         sources once, needs internet).

  The build runs from the App TOP; its configure/RELEASE names PARAS and PARAS_THIRDPARTY.
  1. new IOC (or use paras-testioc):  tools/makeApp.py -t ioc myioc ../myioc
     configure/CONFIG_SITE:           PARAS_BASE_CONFIG ?= config/ca_pva.config
                                      PARAS_BASE_OPTIONS ?= PARAS_PROTO_SPVA=y
  2. in the TOP:                      make OS=FREERTOS BOARD=BZ10V2
     -> paras-thirdparty zynqmp/build-bz10v2 (platform, first time)
        PARAS lib/FREERTOS_ZYNQMP_BZ10V2, cfg/FREERTOS_ZYNQMP_BZ10V2.mk (base)
        bin/FREERTOS_ZYNQMP_BZ10V2/myioc (image: iocBoot/iocmyioc/st.cmd, db/, dbd/ as /paras)
        bin/FREERTOS_ZYNQMP_BZ10V2/myioc.boot/BOOT.BIN (SD card, FAT32) and notices/
     iocBoot/iocmyioc/env, board.hal, id/ (key.pem cert.pem ca.pem): also in the image
     ZYNQMP_ENTROPY=trng ZYNQMP_TRNG_BASE=0x...   Secure PVA entropy (default none on boards)
     PARAS_BASE_OPTIONS="... ZYNQMP_TASK_STACK_KB=128"   stack of every PARAS task
  QEMU: OS=FREERTOS BOARD=QEMU; make run-qemu OS=FREERTOS BOARD=QEMU IOC=myioc
  ZCU216: OS=FREERTOS BOARD=ZCU216 (IP 192.168.1.20; paras-thirdparty zynqmp/vendor/zcu216)

  Base's own demos and driver tests (core developers):
     Z="OS=FREERTOS BOARD=BZ10V2 PARAS_THIRDPARTY=<paras-thirdparty>"
     make $$Z PARAS_CONFIG=config/ca_pva.config ZYNQMP_ROOTFS_DB=x.db zynqmp-bootbin
     make $$Z ZYNQMP_TEST_SRC=test.cpp ZYNQMP_ROOTFS_BOARD=b.hal zynqmp-test
  Another Vivado design (e.g. design_2 with the AXI DMA): FSBL and bitstream from its Vitis export
     <paras-thirdparty>/zynqmp/scripts/build-fsbl.sh <vitis>/platform/zynqmp_fsbl <out-dir>
     <paras-thirdparty>/zynqmp/scripts/make-bootbin.sh BOARD=bz10v2 FSBL=<out-dir>/fsbl.elf \\
         BIT=<vitis>/platform/hw/sdt/design_2_wrapper.bit APP=<elf> OUT=BOOT.BIN
  Console: UART 115200 8N1.  Network: 192.168.1.10 (bsp/bz10v2).  Shell: netstat memstat tasks dbior
endef

define PARAS_HELP_TESTS
TESTS (Linux)
  make OS=LINUX test                                   all tests for the selected configuration
  make OS=LINUX PARAS_CONFIG=config/ca_pva.config test  + CA, CA/PVA end to end, framework
  make OS=LINUX check-configs                          every preset builds; OSAL, portability, HAL checks
  Groups: test-hal test-hal-ioc test-drvtest test-framework test-modbus test-stream test-llrf
          test-ca-e2e test-capva-e2e test-pva-integration test-client-tools test-menuconfig
          test-keypad-steering test-iocdb test-scanner test-epics-semantics
  Robustness: test-hostile test-ca-server-hostile test-pva-server-hostile test-client-*-hostile
  Coverage:   make OS=LINUX coverage | coverage-mcdc   (docs/COVERAGE.md)
  All test target names: grep -o '^test-[a-z0-9-]*' Makefile
endef

export PARAS_HELP_MAIN PARAS_HELP_PLATFORMS PARAS_HELP_CONFIGS PARAS_HELP_DB PARAS_HELP_EXAMPLES \
       PARAS_HELP_TOOLS PARAS_HELP_QT PARAS_HELP_SIM PARAS_HELP_HAL PARAS_HELP_FRAMEWORK \
       PARAS_HELP_ZYNQMP PARAS_HELP_TESTS

PARAS_VERSION ?= $(shell cat VERSION 2>/dev/null)

.PHONY: help help-all $(addprefix help-,$(HELP_TOPICS))
help:
	@echo "$$PARAS_HELP_MAIN"
help-platforms:
	@echo "$$PARAS_HELP_PLATFORMS"
help-configs:
	@echo "$$PARAS_HELP_CONFIGS"
help-db:
	@echo "$$PARAS_HELP_DB"
help-examples:
	@echo "$$PARAS_HELP_EXAMPLES"
help-tools:
	@echo "$$PARAS_HELP_TOOLS"
help-qt:
	@echo "$$PARAS_HELP_QT"
help-sim:
	@echo "$$PARAS_HELP_SIM"
help-hal:
	@echo "$$PARAS_HELP_HAL"
help-framework:
	@echo "$$PARAS_HELP_FRAMEWORK"
help-zynqmp:
	@echo "$$PARAS_HELP_ZYNQMP"
help-tests:
	@echo "$$PARAS_HELP_TESTS"

# Generated from config/components.mk: always the options of this tree.
help-devices:
	@echo "DEVICE SUPPORT (DTYP) - in this build: OS=$(OS), $(if $(PARAS_CONFIG),$(PARAS_CONFIG),config/paras.config)"
	@printf '  %-10s %-20s %-36s %s\n' RECORD DTYP OPTION BUILD
	@$(foreach o,$(PARAS_DEVICE_OPTIONS),printf '  %-10s %-20s %-36s %s\n' '$($(o)_RECORD)' '$($(o)_DTYP)' '$(o)' '$(if $(call paras_on,$(o)),y,n)';)
	@echo "  In a record: field(DTYP, \"<DTYP>\") plus INP/OUT as the device support's doc says:"
	@echo "    Soft Channel: constant or link | Driver: \"@<driver> <PARAM>\" (docs/HAL.md) |"
	@echo "    stream: \"@file.proto cmd port\" (docs/STREAM.md) | Modbus: docs/MODBUS.md | LLRF: Demo/LLRFController"
	@echo "  Change: make OS=$(OS) menuconfig, or <OPTION>=y|n on the command line."

help-records:
	@echo "RECORD TYPES - in this build: OS=$(OS), $(if $(PARAS_CONFIG),$(PARAS_CONFIG),config/paras.config)"
	@printf '  %-36s %s\n' OPTION BUILD
	@$(foreach o,$(PARAS_RECORD_OPTIONS),printf '  %-36s %s\n' '$(o)' '$(if $(call paras_on,$(o)),y,n)';)

help-all: help $(addprefix help-,$(filter-out all,$(HELP_TOPICS)))
