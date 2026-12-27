/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#ifndef BOARD_H
#define BOARD_H

/* RISC-V, QEMU virt with 32 bits. Everything is in its RAM: the simulated flash, too. Must agree with firmware.ld and tools/qemu.py. */
#define MODRAM_SIZE   0x00040000u
#if defined LAYOUT_LIKE_STM32F746 /* the loader tests: see port/qemu_mps2/board.h */
#define SECTOR_SIZE   0x8000u
#define SLOT_SIZE     0x00040000u
#define SLOT_COUNT    3u
#else
#define SECTOR_SIZE   0x1000u
#if defined LAYOUT_TINY_SLOTS
#define SLOT_SIZE     0x00000100u
#define SLOT_COUNT    12u
#elif defined LAYOUT_FOUR_SLOTS
#define SLOT_SIZE     0x00040000u
#define SLOT_COUNT    4u
#else
#define SLOT_SIZE     0x00010000u
#define SLOT_COUNT    16u
#endif
#endif
#define REGISTRY_ADDR 0x80080000u /* two sectors */
#define SLOT_ADDR     0x80100000u
#define STAGING_ADDR  0x80200000u
#define STAGING_SIZE  0x00050000u
#define STAGING_COUNT 6u
#define MODRAM_ADDR   0x80600000u
/* What tasks may read, with memory protection */
#define FLASH_REGION_ADDR 0x80000000u
#define FLASH_REGION_SIZE 0x00200000u

#define CPU_HZ         10000000u /* the timer; the processor has no clock of its own here */
#define MTIME_ADDR     0x0200BFF8u
#define MTIMECMP_ADDR  0x02004000u
#define UART0          0x10000000u
#define UART0_IRQ      10
#define PLIC           0x0C000000u
#define BOARD_SIMULATED 1 /* time does not follow real cycles */

#include "../common/board_api.h"
#endif
