/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#ifndef BOARD_H
#define BOARD_H

/* Memory map (QEMU mps2-an385). Must agree with firmware.ld and tools/run_qemu.py. */
#if defined LAYOUT_LIKE_STM32F746 /* same proportions, for the loader tests */
#define SECTOR_SIZE   0x8000u
#define SLOT_SIZE     0x00040000u
#define SLOT_COUNT    3u
#define MODRAM_SIZE   0x00008000u
#else
#define SECTOR_SIZE   0x1000u
#define MODRAM_SIZE   0x00040000u
#if defined LAYOUT_TINY_SLOTS /* loader tests: small modules that need several slots */
#define SLOT_SIZE     0x00000100u
#define SLOT_COUNT    12u
#elif defined LAYOUT_FOUR_SLOTS /* loader tests: easy to fill */
#define SLOT_SIZE     0x00040000u
#define SLOT_COUNT    4u
#else
#define SLOT_SIZE     0x00010000u
#define SLOT_COUNT    16u
#endif
#endif
#define REGISTRY_ADDR 0x00080000u /* two sectors */
#define SLOT_ADDR     0x00100000u
#define STAGING_ADDR  0x00200000u
#define STAGING_SIZE  0x00050000u
#define STAGING_COUNT 6u
#define MODRAM_ADDR   0x20200000u

/* What tasks without privileges may read and run: a power of two, aligned to it. Everything in the flash, for lack of regions */
#define FLASH_REGION_ADDR 0u
#define FLASH_REGION_SIZE 0x00200000u

#define CPU_HZ        25000000u
#define UART0         0x40004000u
#define UART0_IRQ     0
#define UART1         0x40005000u /* firmware/interop */
#define WATCHDOG      0x40008000u
#define BOARD_HAS_ETHERNET 1
/* The simulated Cortex-M7 is the same board with Ethernet elsewhere */
#define ETH_BASE      ((*(volatile uint32_t *)0xE000ED00u >> 4 & 0xFFF) == 0xC27 ? 0xA0000000u : 0x40200000u)
#define BOARD_SIMULATED 1 /* time does not follow real cycles */

#include "../common/board_api.h"
#endif
