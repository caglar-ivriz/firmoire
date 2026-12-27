/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#ifndef BOARD_H
#define BOARD_H
/* STM32F746G-DISCO. Must agree with firmware.ld and tools/board.py.
 *
 * Internal flash (1 MB, one bank):       RAM:
 *   0     32 KB  boot stub                 DTCM  32 KB  modules
 *   1-2   32 KB  registry                  DTCM  32 KB  .noinit
 *   3     32 KB  free                      SRAM 256 KB  firmware, heap, stack
 *   4    128 KB  firmware, test packages
 *   5-7  256 KB  module slots
 * With PORT=stm32f746-qspi the slots are in the external flash instead, 64 KB each, and
 * sectors 5-7 are free.
 *
 * DTCM is not cached, so .noinit survives a reset without a cache clean. */
#define SECTOR_SIZE   0x8000u
#define REGISTRY_ADDR 0x08008000u
#ifdef SLOTS_IN_QSPI
#define SLOT_ADDR     0x90800000u /* was blank on the board used for development */
#define SLOT_SIZE     0x00010000u /* the largest erase unit of that flash */
#define SLOT_COUNT    32u
#else
#define SLOT_ADDR     0x08040000u
#define SLOT_SIZE     0x00040000u
#define SLOT_COUNT    3u
#endif
#define MODRAM_ADDR   0x20000000u
#define MODRAM_SIZE   0x00008000u

/* For now, packages are linked into the test firmware instead of downloaded. */
#ifndef __ASSEMBLER__
extern const unsigned char board_packages[];
#endif
#define STAGING_ADDR  ((uint32_t)board_packages)
#ifndef STAGING_SIZE
#define STAGING_SIZE  0x00010000u /* distance between packages */
#endif
#define STAGING_COUNT 6u

/* What tasks without privileges may read and run: a power of two, aligned to it. Everything in the flash, for lack of regions */
#define FLASH_REGION_ADDR 0x08000000u
#define FLASH_REGION_SIZE 0x00100000u

#define CPU_HZ        216000000u
#define BOARD_HAS_TRNG 1
#define BOARD_HAS_TEMPERATURE 1
#define BOARD_HAS_LCD  1 /* lcd.h */
#define BOARD_HAS_TOUCH 1
#define BOARD_HAS_ETHERNET 1
#define BOARD_HAS_LED  1

#include "../common/board_api.h"
#ifndef __ASSEMBLER__
extern uint32_t board_entropy_restarts, board_entropy_status;
/* For firmware/torture. The watchdog resets the chip after about ms (at most 4000), fed or not. */
void board_reset_after(uint32_t ms);
bool board_watchdog_fired(void); /* caused the last reset */
#endif
#endif
