# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
# ST25DV-DISCOVERY (STM32F405, Cortex-M4): make PORT=stm32f405, then see tools/board.py
CPU            := -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=softfp -mthumb
PORT_FLAGS     := -isystem $(TP)/cmsis/CMSIS/Core/Include -Iport/common -isystem $(TP)/cmsis_f4/Include
PORT_SRC       := $(addprefix port/stm32f405/,board.c lcd.c touch.c) $(addprefix port/common/,stm32.c stm32_console.c stm32_flash.c stm32_boot.S)
# Missing: freertos needs 200 KB of heap, recovery more staging memory; no driver for the screen; no Ethernet.
PORT_FIRMWARES := porttest osaltest osaltest-protected demo smoke library watchdog signature baremetal hwbench torture live ota tasks tasks-protected osaltest-rtx tasks-rtx osaltest-rtx-protected tasks-rtx-protected osaltest-os2free tasks-os2free cplusplus filter entropy screen display
FREERTOS_PORT  := ARM_CM4F
FLAGS_ota      := -DconfigTOTAL_HEAP_SIZE=96*1024
EMBED          := 1
STAGING_demo   := 0x800
STAGING_watchdog := 0x800
STAGING_signature := 0x800
STAGING_cplusplus := 0x800
STAGING_filter := 0x1000
export FIRMOIRE_CHIP := f405
CONFINED_AREA  := 64*1024 # 128 KB of RAM
