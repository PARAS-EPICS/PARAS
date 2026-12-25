# SPDX-License-Identifier: LicenseRef-PARAS
# -----------------------------------------------------------------------------
# PARAS - FreeRTOS + FreeRTOS+TCP on ZynqMP Cortex-A53, built WITHOUT Vitis
#
# Everything is compiled from source (like the RTEMS build):
#   ../src/embeddedsw               Xilinx standalone BSP (startup, MMU, cache,
#                                   GIC/GEM drivers) + Xilinx FreeRTOS CA53 port
#   ../src/FreeRTOS-Plus-TCP        TCP/IP stack + xilinx_ultrascale GEM driver
#   bsp/<board>/                    hand-written xparameters.h etc. (no XSA)
#   port/                           platform glue for PARAS (tick, time, net, console, locks)
#
# Targets:
#   smoke_test.elf      FreeRTOS + TCP only (boot, tick, network, TCP echo)
#   libzynqmp_freertos.a, libfreertos_tcp.a, lscript.ld, paras-platform.mk
#                       the platform PARAS links against: PARAS itself is
#                       built by its own Makefile with
#                         make OS=FREERTOS FREERTOS_PORT=ZYNQMP ZYNQMP_PLATFORM=<this build dir>
# -----------------------------------------------------------------------------
cmake_minimum_required(VERSION 3.20)
project(paras_freertos_zynqmp C CXX ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---- Options ---------------------------------------------------------------
set(PARAS_BOARD      "qemu-zcu102" CACHE STRING "Board config directory under bsp/")
set(PARAS_GEM_INDEX  "0"           CACHE STRING "PS GEM used for Ethernet (0..3): 0 for QEMU, board value (e.g. 3) for BZ10V2")
set(PARAS_CNTFRQ_HZ  "62500000"    CACHE STRING "Generic timer frequency (QEMU 62.5 MHz, board usually 100 MHz)")
option(PARAS_QEMU    "Build for QEMU (UART init, skip HW-only asserts)" ON)
set(PARAS_DDR_SIZE   "0x7FF00000"  CACHE STRING "DDR given to the linker script")
set(PARAS_STACK_SIZE "0x10000"     CACHE STRING "Boot / main() stack")
# Network: empty = the board's default from bsp/<board>/xparameters.h
# (QEMU 10.0.3.15, BZ10V2 192.168.1.10). Set e.g. -DPARAS_NET_IP=10,1,2,3
set(PARAS_NET_IP     "" CACHE STRING "IPv4 address a,b,c,d (empty: board default)")
set(PARAS_NET_MASK   "" CACHE STRING "Netmask (empty: board default)")
set(PARAS_NET_GW     "" CACHE STRING "Gateway (empty: board default)")
set(PARAS_NET_MAC    "" CACHE STRING "MAC 0x..,0x.. (empty: board default)")
set(PARAS_HEAP_SIZE  "0x20000000"  CACHE STRING "Heap for malloc, C++ new and FreeRTOS (heap_3), 512 MB")

# This is paras-thirdparty/zynqmp: the downloads are in ../src (make fetch).
get_filename_component(PARAS_THIRDPARTY "${CMAKE_SOURCE_DIR}/.." ABSOLUTE)
set(ESW "${PARAS_THIRDPARTY}/src/embeddedsw")
set(TCP "${PARAS_THIRDPARTY}/src/FreeRTOS-Plus-TCP")
set(BOARD_DIR "${CMAKE_SOURCE_DIR}/bsp/${PARAS_BOARD}")

foreach(_d "${ESW}/lib/bsp/standalone" "${TCP}/source" "${BOARD_DIR}")
  if(NOT EXISTS "${_d}")
    message(FATAL_ERROR "Missing ${_d} - run make -C ${PARAS_THIRDPARTY} fetch first")
  endif()
endforeach()

# ---- Linker script from Xilinx's own A53 template ---------------------------
set(STACK_SIZE ${PARAS_STACK_SIZE})
set(HEAP_SIZE  ${PARAS_HEAP_SIZE})
set(CODE psu_ddr_0)
set(DATA psu_ddr_0)
set(MEMORY_SECTION "MEMORY\n{\n   psu_ddr_0 : ORIGIN = 0x0, LENGTH = ${PARAS_DDR_SIZE}\n}")
configure_file("${ESW}/scripts/linker_files/lscript_a53.ld.in"
               "${CMAKE_BINARY_DIR}/lscript.ld" @ONLY)
# Make the linker pull the platform's newlib system calls and console out of
# the archives even when the first reference only appears late in the link
# (seen with _sbrk when linking PARAS).
file(APPEND "${CMAKE_BINARY_DIR}/lscript.ld"
  "\n/* PARAS platform: always link these (newlib system calls, console) */\n"
  "EXTERN(_sbrk _write _read _open _close _lseek _fstat _isatty _exit outbyte inbyte)\n")

# ---- Common compile settings ---------------------------------------------------
set(STANDALONE "${ESW}/lib/bsp/standalone/src")
set(KERNEL     "${ESW}/ThirdParty/bsp/freertos10_xilinx/src/Source")
set(KPORT      "${KERNEL}/portable/GCC/ARM_CA53")
set(DRV        "${ESW}/XilinxProcessorIPLib/drivers")
set(TCP_NI     "${TCP}/source/portable/NetworkInterface/xilinx_ultrascale")

add_library(paras_platform_options INTERFACE)
target_include_directories(paras_platform_options INTERFACE
  "${BOARD_DIR}"
  "${CMAKE_SOURCE_DIR}/port"
  "${STANDALONE}/common"
  "${STANDALONE}/arm/common"
  "${STANDALONE}/arm/common/gcc"
  "${STANDALONE}/arm/ARMv8/64bit"
  "${STANDALONE}/arm/ARMv8/64bit/platform/ZynqMP"
  "${DRV}/scugic/src"
  "${DRV}/emacps/src"
  "${DRV}/uartps/src"
  "${KERNEL}/include"
  "${KPORT}"
  "${TCP}/source/include"
  "${TCP}/source/portable/Compiler/GCC"
  "${TCP_NI}")
target_compile_definitions(paras_platform_options INTERFACE
  FREERTOS_BSP
  ARMA53_64
  PARAS_GEM_INDEX=${PARAS_GEM_INDEX}
  PARAS_CNTFRQ_HZ=${PARAS_CNTFRQ_HZ}U
  $<$<BOOL:${PARAS_QEMU}>:QEMU>)
target_compile_options(paras_platform_options INTERFACE
  $<$<COMPILE_LANGUAGE:C,CXX>:-Wall>)

# ---- 1. Platform: startup + drivers + FreeRTOS kernel + PARAS port glue ----------
add_library(zynqmp_freertos STATIC
  # Xilinx standalone: boot, MMU tables, caches, exceptions, syscalls, printf
  ${STANDALONE}/arm/ARMv8/64bit/gcc/boot.S
  ${STANDALONE}/arm/ARMv8/64bit/gcc/xil-crt0.S
  ${STANDALONE}/arm/ARMv8/64bit/platform/ZynqMP/gcc/translation_table.S
  ${STANDALONE}/arm/ARMv8/64bit/xil_cache.c
  ${STANDALONE}/arm/ARMv8/64bit/xil_mmu.c
  ${STANDALONE}/arm/common/xil_exception.c
  ${STANDALONE}/arm/common/vectors.c
  ${STANDALONE}/arm/common/xil_spinlock.c
  ${STANDALONE}/arm/common/gcc/_exit.c
  ${STANDALONE}/arm/common/gcc/abort.c
  ${STANDALONE}/arm/common/gcc/errno.c
  ${STANDALONE}/arm/common/gcc/getpid.c
  ${STANDALONE}/arm/common/gcc/kill.c
  ${STANDALONE}/arm/common/gcc/write.c
  ${STANDALONE}/common/xil_assert.c
  ${STANDALONE}/common/xil_printf.c
  ${STANDALONE}/common/print.c
  ${STANDALONE}/common/xplatform_info.c
  ${STANDALONE}/common/xil_sutil.c
  # Drivers (config tables *_g.c read xparameters.h)
  ${DRV}/scugic/src/xscugic.c
  ${DRV}/scugic/src/xscugic_g.c
  ${DRV}/scugic/src/xscugic_hw.c
  ${DRV}/scugic/src/xscugic_intr.c
  ${DRV}/scugic/src/xscugic_sinit.c
  ${DRV}/emacps/src/xemacps.c
  ${DRV}/emacps/src/xemacps_bdring.c
  ${DRV}/emacps/src/xemacps_hw.c
  ${DRV}/emacps/src/xemacps_pcs.c
  ${DRV}/emacps/src/xemacps_control.c
  ${DRV}/emacps/src/xemacps_g.c
  ${DRV}/emacps/src/xemacps_intr.c
  ${DRV}/uartps/src/xuartps_hw.c
  # FreeRTOS kernel + Xilinx Cortex-A53 port (EL3, GIC-400)
  ${KERNEL}/tasks.c
  ${KERNEL}/queue.c
  ${KERNEL}/list.c
  ${KERNEL}/timers.c
  ${KERNEL}/event_groups.c
  ${KERNEL}/stream_buffer.c
  ${KERNEL}/portable/MemMang/heap_3.c   # pvPortMalloc -> malloc, as in the POSIX build
  ${KPORT}/port.c
  ${KPORT}/portASM.S
  ${KPORT}/port_asm_vectors.S
  # PARAS glue
  port/tick_generic_timer.c
  port/xil_time_freertos.c
  port/newlib_lock_freertos.c
  port/heap_stats.c          # _sbrk() + xPortGetFreeHeapSize() etc. for heap_3
  port/paras_console.c      # also provides outbyte()/inbyte() for printf
  port/paras_romfs.c        # open/read/... on the file archive linked into the image
  port/xemacps_intr_paras.c)  # GEM IRQ handler safe for clear-on-read ISR (QEMU)
# Its XEmacPs_IntrHandler (MIT, derived from embeddedsw; in paras-thirdparty)
# replaces the vendor one
set_source_files_properties(${DRV}/emacps/src/xemacps_intr.c PROPERTIES
  COMPILE_DEFINITIONS "XEmacPs_IntrHandler=XEmacPs_IntrHandler_Vendor")
target_link_libraries(zynqmp_freertos PUBLIC paras_platform_options)

# ---- 2. FreeRTOS+TCP + ZynqMP GEM driver ------------------------------------------
file(GLOB TCP_CORE_SRC "${TCP}/source/*.c")
add_library(freertos_tcp STATIC
  ${TCP_CORE_SRC}
  ${TCP}/source/portable/BufferManagement/BufferAllocation_1.c
  ${TCP_NI}/NetworkInterface.c
  ${TCP_NI}/uncached_memory.c
  ${TCP_NI}/x_emacpsif_dma.c
  ${TCP_NI}/x_emacpsif_hw.c
  ${TCP_NI}/x_emacpsif_physpeed.c
  port/paras_net.c
  port/paras_netlog.c)   # non-blocking FreeRTOS_printf
target_link_libraries(freertos_tcp PUBLIC paras_platform_options)
set(_net_defs "")
foreach(_v PARAS_NET_IP PARAS_NET_MASK PARAS_NET_GW PARAS_NET_MAC)
  if(NOT "${${_v}}" STREQUAL "")
    list(APPEND _net_defs "${_v}=${${_v}}")
  endif()
endforeach()
if(_net_defs)
  set_source_files_properties(port/paras_net.c PROPERTIES COMPILE_DEFINITIONS "${_net_defs}")
endif()
message(STATUS "PARAS network: ${_net_defs} (rest from bsp/${PARAS_BOARD}/xparameters.h)")
# third-party code: keep the build log readable
target_compile_options(freertos_tcp PRIVATE -Wno-unused-parameter -Wno-unused-variable)

# ---- Helper: link an ELF against the platform --------------------------------------
function(paras_add_image name)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE
    -Wl,--start-group zynqmp_freertos freertos_tcp stdc++ c m gcc -Wl,--end-group)
  target_link_options(${name} PRIVATE
    "-T${CMAKE_BINARY_DIR}/lscript.ld"
    "-Wl,-Map=${CMAKE_BINARY_DIR}/${name}.map")
  set_target_properties(${name} PROPERTIES LINK_DEPENDS "${CMAKE_BINARY_DIR}/lscript.ld")
  add_custom_command(TARGET ${name} POST_BUILD COMMAND ${CMAKE_SIZE} $<TARGET_FILE:${name}>)
endfunction()

# ---- 3. Smoke test (always) ----------------------------------------------------------
paras_add_image(smoke_test.elf app/smoke_main.c)

# ---- 4. Platform description for the PARAS Makefile ---------------------------------
# PARAS keeps its own build (component selection, generated DBD); it includes
# this file to get the cross compiler, flags, include paths and libraries.
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/paras-platform.mk" CONTENT
"# Generated by ${CMAKE_SOURCE_DIR}/CMakeLists.txt - do not edit.
# PARAS base is built against it:  make OS=FREERTOS FREERTOS_PORT=ZYNQMP ZYNQMP_PLATFORM=${CMAKE_BINARY_DIR}
# (an application TOP does this for its target).
ZYNQMP_BOARD     := ${PARAS_BOARD}
ZYNQMP_CROSS     := ${TOOLCHAIN_PREFIX}
ZYNQMP_CPU_FLAGS := -mcpu=cortex-a53 -march=armv8-a
ZYNQMP_INCLUDES  := -I$<JOIN:$<TARGET_PROPERTY:paras_platform_options,INTERFACE_INCLUDE_DIRECTORIES>, -I>
ZYNQMP_DEFINES   := -D$<JOIN:$<TARGET_PROPERTY:paras_platform_options,INTERFACE_COMPILE_DEFINITIONS>, -D>
ZYNQMP_LIBS      := $<TARGET_FILE:zynqmp_freertos> $<TARGET_FILE:freertos_tcp>
ZYNQMP_LDSCRIPT  := ${CMAKE_BINARY_DIR}/lscript.ld
ZYNQMP_THIRDPARTY := ${PARAS_THIRDPARTY}
ZYNQMP_MBEDTLS_DIR := ${PARAS_THIRDPARTY}/src/mbedtls
")
