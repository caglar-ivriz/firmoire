/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#ifndef BOARD_H
#define BOARD_H
/* ST25DV-DISCOVERY (MB1283) with an STM32F405, Cortex-M4. Must agree with firmware.ld and tools/board.py.
 *
 * Internal flash (1 MB, one bank):       RAM:
 *   0     16 KB  boot stub                 CCM   32 KB  modules
 *   1-2   32 KB  registry                  CCM   32 KB  .noinit
 *   3     16 KB  free                      SRAM 128 KB  firmware, heap, stack
 *   4-5  192 KB  firmware, test packages
 *   6-11 768 KB  module slots
 *
 * The CCM is not reachable for DMA, so a module's own variables cannot be DMA buffers. */
#define SECTOR_SIZE   0x4000u
#define REGISTRY_ADDR 0x08004000u
#define SLOT_ADDR     0x08040000u
#define SLOT_SIZE     0x00020000u
#define SLOT_COUNT    6u
#define MODRAM_ADDR   0x10000000u
#define MODRAM_SIZE   0x00008000u

#ifndef __ASSEMBLER__
extern const unsigned char board_packages[]; /* linked into the test firmware */
#endif
#define STAGING_ADDR  ((uint32_t)board_packages)
#ifndef STAGING_SIZE
#define STAGING_SIZE  0x00010000u /* distance between packages */
#endif
#define STAGING_COUNT 6u

/* What tasks without privileges may read and run: a power of two, aligned to it. Everything in the flash, for lack of regions */
#define FLASH_REGION_ADDR 0x08000000u
#define FLASH_REGION_SIZE 0x00100000u

#define CPU_HZ        168000000u
#define BOARD_HAS_TRNG 1
#define BOARD_HAS_TEMPERATURE 1
#define BOARD_HAS_LED  2
#define BOARD_HAS_LCD_MEMORY 1 /* lcd.h: a display that keeps the picture itself */
#define BOARD_HAS_TOUCH 1      /* touch.h */

#include "../common/board_api.h"
#ifndef __ASSEMBLER__
extern uint32_t board_entropy_restarts, board_entropy_status;
/* For firmware/torture. The watchdog resets the chip after about ms (at most 4000), fed or not. */
void board_reset_after(uint32_t ms);
bool board_watchdog_fired(void); /* caused the last reset */
#endif
#endif
