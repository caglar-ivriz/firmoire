/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* What the shared STM32 drivers in port/common need to know about this chip and board. */
#ifndef CHIP_H
#define CHIP_H
#include "stm32f405xx.h"

/* stm32.c: factory values of the reference voltage, and of the temperature at 30 and 110 degrees */
#define SENSOR_CAL ((const volatile uint16_t *)0x1FFF7A2Au)
#define TEMPERATURE_CHANNEL 16u

/* stm32_console.c */
#define CONSOLE            USART6
#define CONSOLE_RX_STREAM  DMA2_Stream2
#define CONSOLE_RX_CHANNEL 5u

/* stm32_flash.c */
#define FLASH_ERRORS (FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR | FLASH_SR_SOP)
#define FIRST_REGISTRY_SECTOR 1u
#define FIRST_SLOT_SECTOR     6u
static inline void flash_forget(uint32_t addr, uint32_t size) { /* the flash interface has small caches */
    (void)addr, (void)size;
#ifndef NEGATIVE_CONTROL_STALE_CODE /* defined: hwbench and porttest are expected to fail */
    uint32_t acr = FLASH->ACR, off = acr & ~(FLASH_ACR_ICEN | FLASH_ACR_DCEN);
    FLASH->ACR = off;
    FLASH->ACR = off | FLASH_ACR_ICRST | FLASH_ACR_DCRST;
    FLASH->ACR = off;
    FLASH->ACR = acr;
#endif
    __DSB();
    __ISB();
}
#endif
