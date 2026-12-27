/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#ifndef BOARD_H
#define BOARD_H

/* Cortex-M33 (QEMU mps2-an505), everything in the secure state. Registry, slots and staging as on mps2-an385, so that the same
 * tests and packages serve both; the drivers are the same files. Must agree with firmware.ld and tools/run_qemu.py. */
#define SECTOR_SIZE   0x1000u
#ifndef FLASH_WRITE_SIZE
#define FLASH_WRITE_SIZE 16u /* as an STM32U5 or H5: a simulated flash that takes each unit only once */
#endif
#define SLOT_SIZE     0x00010000u
#define SLOT_COUNT    16u
#define REGISTRY_ADDR 0x00080000u /* two sectors */
#define SLOT_ADDR     0x00100000u
#define STAGING_ADDR  0x00200000u
#define STAGING_SIZE  0x00050000u
#define STAGING_COUNT 6u
#define MODRAM_ADDR   0x28200000u
#define MODRAM_SIZE   0x00040000u

/* What tasks without privileges may read and run */
#define FLASH_REGION_ADDR 0u
#define FLASH_REGION_SIZE 0x00200000u

#define CPU_HZ        20000000u
#define UART0         0x50200000u
#define UART0_IRQ     32
#define UART1         0x50201000u /* firmware/interop */
#define WATCHDOG      0x50081000u
#define BOARD_HAS_ETHERNET 1
#define ETH_BASE      0x52000000u
#define BOARD_SIMULATED 1 /* time does not follow real cycles */

#include "../common/board_api.h"
#endif
