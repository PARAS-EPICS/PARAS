# SPDX-License-Identifier: LicenseRef-PARAS
# -----------------------------------------------------------------------------
# CMake toolchain file: bare-metal AArch64 (Cortex-A53, ZynqMP) - no Vitis needed
#
# Compiler: Arm GNU Toolchain "aarch64-none-elf" (developer.arm.com) or the
# xPack build (github.com/xpack-dev-tools/aarch64-none-elf-gcc-xpack).
# Put its bin/ directory on PATH, or pass -DTOOLCHAIN_PREFIX=/path/bin/aarch64-none-elf-
# -----------------------------------------------------------------------------
set(CMAKE_SYSTEM_NAME      Generic)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

set(TOOLCHAIN_PREFIX "aarch64-none-elf-" CACHE STRING "Cross compiler prefix")
set(CMAKE_C_COMPILER   ${TOOLCHAIN_PREFIX}gcc)
set(CMAKE_CXX_COMPILER ${TOOLCHAIN_PREFIX}g++)
set(CMAKE_ASM_COMPILER ${TOOLCHAIN_PREFIX}gcc)
set(CMAKE_OBJCOPY      ${TOOLCHAIN_PREFIX}objcopy CACHE FILEPATH "")
set(CMAKE_SIZE         ${TOOLCHAIN_PREFIX}size    CACHE FILEPATH "")

# Cross build: test-compile static libraries only, never run target code
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(_cpu "-mcpu=cortex-a53 -march=armv8-a")
set(CMAKE_C_FLAGS_INIT   "${_cpu} -ffunction-sections -fdata-sections")
set(CMAKE_CXX_FLAGS_INIT "${_cpu} -ffunction-sections -fdata-sections")
set(CMAKE_ASM_FLAGS_INIT "${_cpu}")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-Wl,--gc-sections")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
