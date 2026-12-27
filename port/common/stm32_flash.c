/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Internal flash of STM32F4 and STM32F7 with one bank. Code runs from the same bank: while an operation runs, the
 * CPU stalls as soon as it needs anything from flash that is not in the cache. An erase takes one to two seconds, so do
 * not count on interrupts being served. In chip.h:
 *   FLASH_ERRORS          error flags of the status register
 *   FIRST_REGISTRY_SECTOR, FIRST_SLOT_SECTOR   numbers for the erase command
 *   flash_forget(addr, size)   afterwards, neither data reads nor instruction fetches may see old contents
 *   EXTERNAL_FLASH_ADDR   optional: from there on external_flash_erase() and external_flash_program() are used */
#include "chip.h"
#include "board.h"

#define PSIZE_32 FLASH_CR_PSIZE_1 /* needs a supply of 2.7 V or more */

uint32_t flash_power_cut_after;

static bool finish(void) {
    __DSB();
    while (FLASH->SR & FLASH_SR_BSY) {}
    uint32_t errors = FLASH->SR & FLASH_ERRORS;
    FLASH->SR = errors | FLASH_SR_EOP; /* write 1 to clear */
    return errors == 0;
}
static void begin(uint32_t cr) {
    board_watchdog_feed();
    while (FLASH->SR & FLASH_SR_BSY) {}
    if (FLASH->CR & FLASH_CR_LOCK) {
        FLASH->KEYR = 0x45670123u;
        FLASH->KEYR = 0xCDEF89ABu;
    }
    FLASH->SR = FLASH_ERRORS | FLASH_SR_EOP;
    FLASH->CR = cr;
}
static void end(uint32_t addr, uint32_t size) {
    FLASH->CR = FLASH_CR_LOCK;
    __DSB();
    flash_forget(addr, size);
}

bool flash_erase(uint32_t addr, uint32_t size) {
    if (!flash_may_change(addr, size)) return false;
    bool registry = addr < REGISTRY_ADDR + 2 * SECTOR_SIZE && addr >= REGISTRY_ADDR, ok = true;
    uint32_t unit = registry ? SECTOR_SIZE : SLOT_SIZE, base = registry ? REGISTRY_ADDR : SLOT_ADDR;
    if ((addr - base) % unit || size % unit) return false;
#ifdef EXTERNAL_FLASH_ADDR
    if (addr >= EXTERNAL_FLASH_ADDR) return external_flash_erase(addr, size);
#endif
    for (uint32_t a = addr; ok && a < addr + size; a += unit) {
        uint32_t sector = (registry ? FIRST_REGISTRY_SECTOR : FIRST_SLOT_SECTOR) + (a - base) / unit;
        begin(FLASH_CR_SER | PSIZE_32 | sector << FLASH_CR_SNB_Pos);
        FLASH->CR |= FLASH_CR_STRT;
        ok = finish();
    }
    end(addr, size);
    return ok;
}

bool flash_program(uint32_t addr, const void *src, uint32_t size) {
    if (!flash_may_change(addr, size)) return false;
#ifdef EXTERNAL_FLASH_ADDR
    if (addr >= EXTERNAL_FLASH_ADDR) {
        bool cut = flash_power_cut_after && flash_power_cut_after <= size / 4;
        if (cut) size = flash_power_cut_after * 4;
        else if (flash_power_cut_after) flash_power_cut_after -= size / 4;
        bool done = external_flash_program(addr, src, size);
        if (cut) {
            kprintf("test: power cut at %x\n", addr + size - 4);
            board_reset();
        }
        return done;
    }
#endif
    const uint32_t *s = src;
    volatile uint32_t *d = (volatile uint32_t *)addr;
    bool ok = true;
    begin(FLASH_CR_PG | PSIZE_32);
    for (uint32_t i = 0; ok && i < size / 4; i++) {
        ok = (d[i] & s[i]) == s[i]; /* only a blank or matching word can take it */
        if (!ok) break;
        d[i] = s[i];
        ok = finish();
        if (flash_power_cut_after && --flash_power_cut_after == 0) {
            kprintf("test: power cut at %x\n", (uint32_t)&d[i]);
            board_reset();
        }
    }
    end(addr, size);
    return ok;
}
