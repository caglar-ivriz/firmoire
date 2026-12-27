/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#ifndef BOARD_H
#define BOARD_H
/* Any Zephyr board. The memory map comes from the devicetree: port/zephyr/boards/BOARD.overlay,
 * dts/bindings/firmoire,memory.yaml. */
#include <zephyr/devicetree.h>

#define FIRMOIRE_NODE DT_NODELABEL(firmoire)
#define SECTOR_SIZE   DT_PROP(FIRMOIRE_NODE, registry_sector_size)
#define REGISTRY_ADDR DT_PROP(FIRMOIRE_NODE, registry)
#define SLOT_ADDR     DT_PROP(FIRMOIRE_NODE, slots)
#define SLOT_SIZE     DT_PROP(FIRMOIRE_NODE, slot_size)
#define SLOT_COUNT    DT_PROP(FIRMOIRE_NODE, slot_count)
#define MODRAM_ADDR   DT_REG_ADDR(DT_PROP(FIRMOIRE_NODE, module_ram))
#define MODRAM_SIZE   DT_REG_SIZE(DT_PROP(FIRMOIRE_NODE, module_ram))
#ifdef CONFIG_FIRMOIRE_PROTECT
/* so that the MPU can open the RAM of one module and nothing else */
#ifdef CONFIG_ARMV8_M_MAINLINE
#define MODRAM_REGIONS 32
#else
#define MODRAM_REGIONS 1
#endif
#endif
#define STAGING_SIZE  0x00010000u /* for module_install() */

/* A section of its own, because Zephyr's .noinit can be in RAM with a cache, which loses it in a watchdog reset */
#define BOARD_KEPT __attribute__((section("FIRMOIRE_KEPT")))

#define CPU_HZ CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC
#if DT_HAS_CHOSEN(zephyr_entropy)
#define BOARD_HAS_TRNG 1
#endif
#if DT_HAS_COMPAT_STATUS_OKAY(gpio_leds)
#define BOARD_HAS_LED DT_CHILD_NUM(DT_COMPAT_GET_ANY_STATUS_OKAY(gpio_leds))
#endif
#if DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(die_temp))
#define BOARD_HAS_TEMPERATURE 1
#endif
#if DT_HAS_CHOSEN(zephyr_display)
#define BOARD_HAS_LCD_MEMORY 1 /* lcd.h */
#endif
#ifdef CONFIG_QEMU_TARGET
#define BOARD_SIMULATED 1
#define ETH_BASE (DT_NODE_EXISTS(DT_NODELABEL(eth0)) ? DT_REG_ADDR(DT_NODELABEL(eth0)) : 0) /* port/qemu_mps2/eth.c */
#endif

/* What the flash writes at once */
#if DT_NODE_HAS_PROP(FIRMOIRE_NODE, write_size)
#define FLASH_WRITE_SIZE DT_PROP(FIRMOIRE_NODE, write_size)
#elif DT_NODE_HAS_PROP(DT_CHOSEN(zephyr_flash), write_block_size)
#if DT_PROP(DT_CHOSEN(zephyr_flash), write_block_size) > 4
#define FLASH_WRITE_SIZE DT_PROP(DT_CHOSEN(zephyr_flash), write_block_size)
#endif
#endif

/* Zephyr has functions with these names */
#define flash_erase   firmoire_flash_erase
#define flash_program firmoire_flash_program
#include "../common/board_api.h"
#endif
