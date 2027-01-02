# SPDX-License-Identifier: LicenseRef-PARAS
# PARAS PVAServerDemo as a Zephyr application.
#
#   west build -b native_sim Demo/PVAServerDemo/zephyr
#   west build -b qemu_cortex_a53 Demo/PVAServerDemo/zephyr -- \
#       -DPARAS_CONFIG=config/pva.config -DPARAS_DB=tests/db/paras_all_records.db
#   west build -b bz10v2 Demo/PVAServerDemo/zephyr        (BZ10V2 board, SD card)
#   west build -b bz10v2_qemu Demo/PVAServerDemo/zephyr   (same, QEMU xlnx-zcu102)
#
# Component selection stays in config/components.mk: at configure time this
# file runs `make OS=ZEPHYR zephyr-export`, which writes the selected source
# list, paras_config.h and parasSupport.dbd into the build folder. Changing
# the PARAS configuration re-runs CMake. See OSAL/Zephyr/README_ZEPHYR.md.

cmake_minimum_required(VERSION 3.20.0)

# The BZ10V2 boards (bz10v2, bz10v2_qemu) are board support in paras-thirdparty
# (zephyr/): west build ... -- -DPARAS_THIRDPARTY=<paras-thirdparty>.
if(DEFINED PARAS_THIRDPARTY)
  list(APPEND BOARD_ROOT "${PARAS_THIRDPARTY}/zephyr")
elseif(DEFINED ENV{PARAS_THIRDPARTY})
  list(APPEND BOARD_ROOT "$ENV{PARAS_THIRDPARTY}/zephyr")
endif()

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(paras_pvaserver LANGUAGES C CXX)

get_filename_component(PARAS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)

# Both paths: relative to the PARAS root, or absolute.
set(PARAS_CONFIG "config/pva.config" CACHE STRING
    "PARAS component configuration (PVA only for now)")
set(PARAS_DB "tests/db/paras_all_records.db" CACHE STRING
    "Record database embedded in the image")

if(IS_ABSOLUTE "${PARAS_DB}")
  set(paras_db_file "${PARAS_DB}")
else()
  set(paras_db_file "${PARAS_ROOT}/${PARAS_DB}")
endif()
if(IS_ABSOLUTE "${PARAS_CONFIG}")
  set(paras_config_file "${PARAS_CONFIG}")
else()
  set(paras_config_file "${PARAS_ROOT}/${PARAS_CONFIG}")
endif()
foreach(f "${paras_db_file}" "${paras_config_file}")
  if(NOT EXISTS "${f}")
    message(FATAL_ERROR "PARAS: ${f} not found")
  endif()
endforeach()

# ---- Component selection (config/components.mk) -----------------------------
set(PARAS_EXPORT_DIR "${CMAKE_BINARY_DIR}/paras")
find_program(PARAS_MAKE NAMES make gmake REQUIRED)
execute_process(
  COMMAND "${PARAS_MAKE}" -C "${PARAS_ROOT}" --no-print-directory
          OS=ZEPHYR "BUILD_DIR=${PARAS_EXPORT_DIR}" "PARAS_CONFIG=${paras_config_file}"
          zephyr-export
  RESULT_VARIABLE paras_export_result
  OUTPUT_VARIABLE paras_export_output
  ERROR_VARIABLE  paras_export_output)
if(NOT paras_export_result EQUAL 0)
  message(FATAL_ERROR "PARAS: make OS=ZEPHYR zephyr-export failed:\n${paras_export_output}")
endif()
include("${PARAS_EXPORT_DIR}/paras_zephyr.cmake")
message(STATUS "PARAS ${PARAS_VERSION}: ${PARAS_CONFIG_USED}, database ${PARAS_DB}")

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${paras_config_file}"
  "${PARAS_ROOT}/config/paras.config"
  "${PARAS_ROOT}/config/components.mk"
  "${PARAS_ROOT}/Makefile"
  "${PARAS_ROOT}/VERSION")

# ---- Sources -------------------------------------------------------------------
list(TRANSFORM PARAS_SOURCES PREPEND "${PARAS_ROOT}/")
target_sources(app PRIVATE src/zephyr_main.cpp ${PARAS_SOURCES})

# Same include paths as the Makefile (COMMON_INCLUDES), plus the Zephyr OSAL.
target_include_directories(app PRIVATE
  "${PARAS_ROOT}"
  "${PARAS_ROOT}/CA"
  "${PARAS_ROOT}/Core"
  "${PARAS_GENERATED_INCLUDE_DIR}"
  "${PARAS_ROOT}/OSAL"
  "${PARAS_ROOT}/OSAL/Zephyr"
  "${PARAS_ROOT}/PVA"
  "${PARAS_ROOT}/Registry"
  "${PARAS_ROOT}/RecordSupport"
  "${PARAS_ROOT}/DeviceSupport"
  "${PARAS_ROOT}/IOC"
  "${PARAS_ROOT}/Demo/PVAServerDemo"
  "${PARAS_ROOT}/Framework"
  "${PARAS_ROOT}/Hal"
  "${PARAS_ROOT}/Driver")

target_compile_definitions(app PRIVATE
  OSAL_TARGET_OS=OSAL_OS_ZEPHYR
  PARAS_OS_ZEPHYR
  PARAS_ZEPHYR_DB_NAME="${PARAS_DB}")

# native_sim's console is the host terminal, which echoes typed characters.
if(BOARD MATCHES "^native_sim")
  target_compile_definitions(app PRIVATE PARAS_CONSOLE_ECHO=0)
endif()

# ---- Embedded database and DBD (no file system needed) ------------------------
set(paras_gen_dir "${ZEPHYR_BINARY_DIR}/include/generated")
generate_inc_file_for_target(app "${paras_db_file}"         "${paras_gen_dir}/paras_db.inc")
generate_inc_file_for_target(app "${PARAS_GENERATED_DBD}"   "${paras_gen_dir}/paras_dbd.inc")
