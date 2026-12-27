/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Pins and commands as in ST's BSP (stm32746g_discovery_qspi.c). */
#include "stm32_gpio.h"
#include "board.h"
#include "cache.h"
#include <string.h>
#include "qspi.h"

#define LINES_1 1u
#define LINES_4 3u
#define CMD(op)      ((uint32_t)(op) | LINES_1 << QUADSPI_CCR_IMODE_Pos)
#define ADDRESS      (LINES_1 << QUADSPI_CCR_ADMODE_Pos | 2u << QUADSPI_CCR_ADSIZE_Pos) /* 24 bits */
#define DATA(lines)  ((lines) << QUADSPI_CCR_DMODE_Pos)
#define DUMMY(n)     ((uint32_t)(n) << QUADSPI_CCR_DCYC_Pos)
#define WRITE        0u
#define READ         (1u << QUADSPI_CCR_FMODE_Pos)
#define MAPPED       (3u << QUADSPI_CCR_FMODE_Pos)

/* Speculative reads of the window while it is not mapped can hang the bus (ST AN4861), so
 * it is only accessible while mapped, and then read-only. */
#ifdef __ZEPHYR__ /* one region, which is reserved in port/zephyr/mpu_regions.c. Tasks need the others, and may only read the slots.
 * So the rest of the window is not closed while it is mapped, and a speculative read behind the end of the chip stops the processor for good.
 * Hence the controller believes that the chip fills the window: it sends 24 bits of the address, so it reads the same 16 MB again. */
#define FSIZE 27u
static void window(bool open) {
    uint32_t masked = __get_PRIMASK();
    __disable_irq();
    __DMB();
    MPU->RNR = QSPI_MPU_REGION;
    MPU->RASR = 0;
    MPU->RBAR = open ? SLOT_ADDR : QSPI_ADDR;
    MPU->RASR = open ? 6u << MPU_RASR_AP_Pos | MPU_RASR_C_Msk | 20u << MPU_RASR_SIZE_Pos | MPU_RASR_ENABLE_Msk
                     : MPU_RASR_XN_Msk | 27u << MPU_RASR_SIZE_Pos | MPU_RASR_ENABLE_Msk;
    __DSB();
    __ISB();
    __set_PRIMASK(masked);
}
_Static_assert(SLOT_COUNT * SLOT_SIZE == 1u << 21 && SLOT_ADDR % (1u << 21) == 0, "the region covers the slots");
#else
#define FSIZE 23u /* 16 MB */
static void window(bool open) {
    __DMB();
    MPU->CTRL = 0;
    MPU->RNR = 0;
    MPU->RBAR = QSPI_ADDR;
    MPU->RASR = MPU_RASR_XN_Msk | 27u << MPU_RASR_SIZE_Pos | MPU_RASR_ENABLE_Msk; /* 256 MB, no access */
    MPU->RNR = 1;
    MPU->RBAR = QSPI_ADDR;
    MPU->RASR = open ? 6u << MPU_RASR_AP_Pos | MPU_RASR_C_Msk | 23u << MPU_RASR_SIZE_Pos | MPU_RASR_ENABLE_Msk : 0;
    MPU->CTRL = MPU_CTRL_PRIVDEFENA_Msk | MPU_CTRL_ENABLE_Msk;
    __DSB();
    __ISB();
}
#endif

static void idle(void) { while (QUADSPI->SR & QUADSPI_SR_BUSY) {} }
static void command(uint32_t ccr, uint32_t addr, void *data, uint32_t len) {
    uint8_t *p = data;
    idle();
    QUADSPI->FCR = QUADSPI_FCR_CTCF | QUADSPI_FCR_CTEF;
    if (len) QUADSPI->DLR = len - 1;
    QUADSPI->CCR = ccr;
    if (ccr & QUADSPI_CCR_ADMODE) QUADSPI->AR = addr;
    for (; len; len--) {
        while (!(QUADSPI->SR & (QUADSPI_SR_FTF | QUADSPI_SR_TCF))) {}
        if (ccr & QUADSPI_CCR_FMODE) *p++ = *(volatile uint8_t *)&QUADSPI->DR;
        else *(volatile uint8_t *)&QUADSPI->DR = *p++;
    }
    while (!(QUADSPI->SR & QUADSPI_SR_TCF)) {}
    QUADSPI->FCR = QUADSPI_FCR_CTCF;
    idle();
}
/* Quad output fast read, 8 dummy cycles: works on both chip types. */
#define READ_ANY    (CMD(0x6B) | ADDRESS | DUMMY(8) | DATA(LINES_4) | MAPPED)
/* Address on four lines too. The Micron chip is set to 10 dummy cycles for this. */
#define READ_MICRON (CMD(0xEB) | LINES_4 << QUADSPI_CCR_ADMODE_Pos | 2u << QUADSPI_CCR_ADSIZE_Pos | \
                     DUMMY(10) | DATA(LINES_4) | MAPPED)
static uint32_t read_command;
static void map(void) {
    idle();
    QUADSPI->CCR = read_command;
    window(true);
}

static void unmap(void) {
    window(false);
    QUADSPI->CR |= QUADSPI_CR_ABORT;
    while (QUADSPI->CR & QUADSPI_CR_ABORT) {}
    idle();
}
static bool finished(void) { /* wait for the end of an erase or write */
    for (uint32_t i = 0; i < 20000000; i++) { /* well over 5 s */
        uint8_t status = 0xFF;
        command(CMD(0x05) | DATA(LINES_1) | READ, 0, &status, 1);
        if (!(status & 1)) return true;
    }
    return false;
}
static bool change(uint32_t ccr, uint32_t addr, const void *src, uint32_t len) {
    board_watchdog_feed();
    uint32_t masked = __get_PRIMASK();
    __disable_irq();
    unmap();
    command(CMD(0x06), 0, NULL, 0); /* write enable */
    command(ccr, addr - QSPI_ADDR, (void *)src, len);
    bool ok = finished();
    map();
    __set_PRIMASK(masked);
    return ok;
}

bool qspi_erase(uint32_t addr, uint32_t size) {
    bool ok = true;
    for (uint32_t a = addr; ok && a < addr + size; a += 0x10000) ok = change(CMD(0xD8) | ADDRESS | WRITE, a, NULL, 0);
    forget_cached(addr, size);
    /* The chips report errors differently, so look at the result. */
    for (const uint32_t *p = (const uint32_t *)addr; ok && p < (const uint32_t *)(addr + size); p++) ok = *p == 0xFFFFFFFF;
    return ok;
}
bool qspi_program(uint32_t addr, const void *src, uint32_t size) {
    const uint8_t *s = src;
    bool ok = true;
    for (uint32_t done = 0, n; ok && done < size; done += n) {
        n = 256 - (addr + done) % 256; /* a write must stay within its page */
        if (n > size - done) n = size - done;
        ok = change(CMD(0x02) | ADDRESS | DATA(LINES_1) | WRITE, addr + done, s + done, n);
    }
    forget_cached(addr, size);
    return ok && !memcmp((const void *)addr, src, size);
}

uint32_t qspi_init(void) {
    window(false);
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIODEN | RCC_AHB1ENR_GPIOEEN;
    RCC->AHB3ENR |= RCC_AHB3ENR_QSPIEN;
    (void)RCC->AHB3ENR;
    RCC->AHB3RSTR |= RCC_AHB3RSTR_QSPIRST;
    RCC->AHB3RSTR &= ~RCC_AHB3RSTR_QSPIRST;
    pin_special(GPIOB, 6, 10, SPEED_VERY_HIGH, PULL_UP); /* chip select */
    pin_special(GPIOB, 2, 9, SPEED_VERY_HIGH, PULL_NONE);
    pin_special(GPIOD, 11, 9, SPEED_VERY_HIGH, PULL_NONE);
    pin_special(GPIOD, 12, 9, SPEED_VERY_HIGH, PULL_NONE);
    pin_special(GPIOE, 2, 9, SPEED_VERY_HIGH, PULL_NONE);
    pin_special(GPIOD, 13, 9, SPEED_VERY_HIGH, PULL_NONE);
    QUADSPI->DCR = FSIZE << QUADSPI_DCR_FSIZE_Pos | 5u << QUADSPI_DCR_CSHT_Pos;
    QUADSPI->CR = 2u << QUADSPI_CR_PRESCALER_Pos | QUADSPI_CR_SSHIFT | QUADSPI_CR_EN; /* 72 MHz */

    command(CMD(0x66), 0, NULL, 0); /* reset enable, reset: previous firmware may have changed its mode */
    command(CMD(0x99), 0, NULL, 0);
    for (volatile int i = 0; i < 20000; i++) {}
    if (!finished()) return 0; /* a reset may have interrupted an erase */
    uint8_t id[3] = {0};
    command(CMD(0x9F) | DATA(LINES_1) | READ, 0, id, 3);
    uint32_t jedec = (uint32_t)id[0] << 16 | (uint32_t)id[1] << 8 | id[2];
    if (jedec != 0x20BA18 && jedec != 0xEF4018) return 0; /* Micron N25Q128A, Winbond W25Q128J */
    read_command = READ_ANY;
    if (jedec == 0x20BA18) { /* settings from ST's BSP; the other type is untested */
        uint8_t config = 0;
        command(CMD(0x85) | DATA(LINES_1) | READ, 0, &config, 1);
        config = (config & 0x0F) | 10u << 4; /* volatile */
        command(CMD(0x06), 0, NULL, 0);
        command(CMD(0x81) | DATA(LINES_1) | WRITE, 0, &config, 1);
        uint8_t now = 0;
        command(CMD(0x85) | DATA(LINES_1) | READ, 0, &now, 1);
        if (now == config) {
            read_command = READ_MICRON;
            QUADSPI->CR = (QUADSPI->CR & ~QUADSPI_CR_PRESCALER) | 1u << QUADSPI_CR_PRESCALER_Pos; /* 108 MHz */
        }
    }
    map();
    return jedec;
}
