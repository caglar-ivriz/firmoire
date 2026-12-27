# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
# STM32F746G-DISCO: make PORT=stm32f746, then see tools/board.py
# softfp: may use the FPU, as the FreeRTOS port requires, but keeps the calling
# convention of the modules, which are built without FPU.
CPU            := -mcpu=cortex-m7 -mfpu=fpv5-sp-d16 -mfloat-abi=softfp -mthumb
PORT_FLAGS     := -isystem $(TP)/cmsis/CMSIS/Core/Include -Iport/common -isystem $(TP)/cmsis_f7/Include
PORT_SRC       := $(addprefix port/stm32f746/,board.c lcd.c touch.c qspi.c sdram.c eth.c) $(addprefix port/common/,stm32.c stm32_console.c stm32_flash.c stm32_boot.S)
ifeq ($(PORT),stm32f746-qspi) # module slots in the external flash
PORT_FLAGS     += -DSLOTS_IN_QSPI
NEEDS_SLOTS    := net # three modules and room to update them
endif
# recovery is missing: two mbedTLS packages do not fit.
PORT_FIRMWARES := porttest osaltest osaltest-protected demo smoke library watchdog signature baremetal freertos hwbench torture live ota tasks tasks-protected osaltest-rtx tasks-rtx osaltest-rtx-protected tasks-rtx-protected osaltest-os2free tasks-os2free cplusplus qspi screen filter entropy $(NEEDS_SLOTS)
FREERTOS_PORT  := ARM_CM7/r0p1
# 320 KB of RAM instead of 4 MB
FLAGS_freertos := -DconfigTOTAL_HEAP_SIZE=200*1024 -DMAX_RANDOMS=1000u -DROUNDS=10
FLAGS_ota      := -DconfigTOTAL_HEAP_SIZE=112*1024
EMBED          := 1
export FIRMOIRE_CHIP := f746
STAGING_demo   := 0x800
STAGING_torture := 0x20000 # it enlarges the package in RAM
STAGING_watchdog := 0x800
STAGING_signature := 0x800
STAGING_cplusplus := 0x800
STAGING_filter := 0x1000
