# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
# A Firmoire firmware on Zephyr. Built by tools/zephyr.sh:
#   cmake -DBOARD=... -DFIRMWARE=tasks|osaltest|porttest port/zephyr
cmake_minimum_required(VERSION 3.20.0)
set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)
list(APPEND DTS_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(firmoire C ASM)
if(NOT FIRMWARE)
  message(FATAL_ERROR "choose a firmware with -DFIRMWARE=")
endif()

target_include_directories(app PRIVATE . ${ROOT}/include ${ROOT}/port/common)
target_sources(app PRIVATE ${ROOT}/firmware/${FIRMWARE}/main.c board.c ${ROOT}/port/common/report.c
               ${ROOT}/loader/loader.c ${ROOT}/loader/update.c ${ROOT}/loader/delta.c)

if(NOT FIRMWARE STREQUAL porttest)
  target_sources(app PRIVATE ${ROOT}/osal/zephyr.c)
endif()

if(CONFIG_FIRMOIRE_PROTECT)
  target_compile_definitions(app PRIVATE OS_PROTECTS)
  if(CONFIG_FIRMOIRE_OSAL_AREA)
    zephyr_linker_sources(NOINIT heap.ld)
  endif()
  target_sources_ifdef(CONFIG_CPU_HAS_CUSTOM_FIXED_SOC_MPU_REGIONS app PRIVATE mpu_regions.c)
  target_include_directories(app PRIVATE ${ZEPHYR_BASE}/arch/arm/include ${ZEPHYR_BASE}/arch/arm/include/cortex_m)
endif()

# Ethernet and the external flash of the STM32F746G-DISCO: our own drivers, which find their own board.h
set(F746 ${ROOT}/port/stm32f746)
if(BOARD MATCHES "^mps2")
  target_sources(app PRIVATE ${ROOT}/port/qemu_mps2/eth.c)
  target_compile_definitions(app PRIVATE BOARD_HAS_ETHERNET=1)
elseif(SLOTS_IN_QSPI)
  target_sources(app PRIVATE ${F746}/eth.c ${F746}/qspi.c)
  set_source_files_properties(${F746}/eth.c ${F746}/qspi.c PROPERTIES COMPILE_OPTIONS "-I${F746}")
  target_compile_definitions(app PRIVATE BOARD_HAS_ETHERNET=1 SLOTS_IN_QSPI QSPI_MPU_REGION=1)
endif()

# Who may install modules: ecdsa, none or custom, see GUIDE.md. ecdsa has its own small part of mbedTLS
set(SIGNING ecdsa CACHE STRING "ecdsa, none or custom")
set(VERIFY_SOURCES "" CACHE STRING "for custom: defines firmoire_signature_good()")
set(SIGNATURE_SIZE 64 CACHE STRING "for custom: bytes")
set(TRUSTED_KEYS ${ROOT}/keys/test_private.pem CACHE STRING "key files that the firmware accepts") # everybody has this one
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/public_key.c DEPENDS ${TRUSTED_KEYS} ${ROOT}/tools/pack.py
                   COMMAND python3 ${ROOT}/tools/pack.py pubkeys firmoire_trusted_key ${CMAKE_BINARY_DIR}/public_key.c ${TRUSTED_KEYS})
set(MBEDTLS ${ROOT}/third_party/mbedtls)
if(SIGNING STREQUAL none)
  add_library(firmoire_verify STATIC ${ROOT}/loader/verify/none.c)
  set(VERIFY_LIBRARY)
elseif(SIGNING STREQUAL custom)
  add_library(firmoire_verify STATIC ${ROOT}/loader/verify/digest.c ${VERIFY_SOURCES})
  set(VERIFY_LIBRARY sha256 platform_util)
elseif(SIGNING STREQUAL ecdsa)
  add_library(firmoire_verify STATIC ${ROOT}/loader/verify/digest.c ${ROOT}/loader/verify/verify.c ${CMAKE_BINARY_DIR}/public_key.c)
  set(VERIFY_LIBRARY bignum bignum_core ecp ecp_curves ecdsa sha256 platform platform_util constant_time asn1parse asn1write)
else()
  message(FATAL_ERROR "SIGNING is ecdsa, none or custom")
endif()
target_compile_definitions(app PRIVATE FIRMOIRE_SIGNATURE_SIZE=${SIGNATURE_SIZE}u)
target_compile_definitions(firmoire_verify PRIVATE FIRMOIRE_SIGNATURE_SIZE=${SIGNATURE_SIZE}u)
target_include_directories(firmoire_verify PRIVATE ${ROOT}/include ${ROOT}/loader/verify ${MBEDTLS}/include)
target_compile_definitions(firmoire_verify PRIVATE MBEDTLS_CONFIG_FILE="config.h")
target_link_libraries(firmoire_verify PRIVATE zephyr_interface)
foreach(f ${VERIFY_LIBRARY})
  target_sources(firmoire_verify PRIVATE ${MBEDTLS}/library/${f}.c)
endforeach()
target_link_libraries(app PRIVATE firmoire_verify)

# Boards whose image does not start where the chip does
if(CONFIG_SOC_FAMILY_STM32)
  target_sources(app PRIVATE ${ROOT}/port/common/stm32_boot.S)
  zephyr_linker_sources(SECTIONS stm32_boot.ld)
endif()
