/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* What the shared STM32 drivers in port/common need to know about this chip and board. */
#ifndef CHIP_H
#define CHIP_H
#include "stm32f746xx.h"
#include "cache.h"

/* stm32.c: factory values of the reference voltage, and of the temperature at 30 and 110 degrees */
#define SENSOR_CAL ((const volatile uint16_t *)0x1FF0F44Au)
#define TEMPERATURE_CHANNEL 18u

/* stm32_console.c */
#define CONSOLE            USART1
#define CONSOLE_RX_STREAM  DMA2_Stream2
#define CONSOLE_RX_CHANNEL 4u
#define CONSOLE_RING_SECTION __attribute__((section(".noinit"))) /* in DTCM, which is not cached */

/* stm32_flash.c */
#define FLASH_ERRORS (FLASH_SR_OPERR | FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_ERSERR)
#define FIRST_REGISTRY_SECTOR 1u
#define FIRST_SLOT_SECTOR     5u
#define flash_forget forget_cached
#ifdef SLOTS_IN_QSPI
#include "qspi.h"
#define EXTERNAL_FLASH_ADDR    QSPI_ADDR
#define external_flash_erase   qspi_erase
#define external_flash_program qspi_program
#endif
#endif
