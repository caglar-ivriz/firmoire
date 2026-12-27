/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* What the loader needs from a project that brings its own startup code and drivers.
 * GUIDE.md, "In your own project", describes each item. */
#ifndef BOARD_H
#define BOARD_H
#include <stdbool.h>
#include <stdint.h>

#define SECTOR_SIZE   0x1000u
#define REGISTRY_ADDR 0x00080000u
#define SLOT_ADDR     0x00100000u
#define SLOT_SIZE     0x00020000u
#define SLOT_COUNT    2u
#define STAGING_SIZE  0x00010000u
#define MODRAM_ADDR   0x20200000u
#define MODRAM_SIZE   0x00010000u

bool flash_erase(uint32_t addr, uint32_t size);
bool flash_program(uint32_t addr, const void *src, uint32_t size);
_Noreturn void board_reset(void);
void kprintf(const char *fmt, ...);
#endif
