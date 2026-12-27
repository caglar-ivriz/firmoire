/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "board.h"

#define REG(a)  (*(volatile uint32_t *)(a))
#define REG8(a) (*(volatile uint8_t *)(a))
#define REG16(a) (*(volatile uint16_t *)(a))

void board_early_init(void) {}
void board_init(void) {
    REG8(UART0 + 2) = 7; /* FIFOs on, empty */
    REG8(UART0 + 1) = 1; /* interrupt when something arrives */
    REG(PLIC + 4 * UART0_IRQ) = 1;         /* priority */
    REG(PLIC + 0x2000) = 1u << UART0_IRQ;  /* for the first processor, in machine mode */
    REG(PLIC + 0x200000) = 0;              /* threshold */
    __asm volatile("csrs mie, %0\n csrsi mstatus, 8" :: "r"(1u << 11));
}
void board_putc(char c) {
    while (!(REG8(UART0 + 5) & 0x20)) {}
    REG8(UART0) = (uint8_t)c;
}
/* An interrupt collects the input. While the buffer is full, the simulator waits: nothing gets lost. */
static volatile uint8_t rx[2048];
static volatile uint32_t rx_in, rx_out;
void board_interrupt(void) {
    uint32_t source = REG(PLIC + 0x200004);
    while (REG8(UART0 + 5) & 1) {
        if (rx_in - rx_out == sizeof rx) {
            REG8(UART0 + 1) = 0; /* board_getc() switches it on again */
            break;
        }
        rx[rx_in % sizeof rx] = REG8(UART0);
        rx_in++;
    }
    if (source) REG(PLIC + 0x200004) = source; /* done */
}
int board_getc(void) {
    if (rx_in == rx_out) return -1;
    uint8_t c = rx[rx_out % sizeof rx];
    rx_out++;
    if (!REG8(UART0 + 1)) REG8(UART0 + 1) = 1;
    return c;
}
#define POWER REG(0x100000) /* QEMU's way to reset or to end */
_Noreturn void board_reset(void) {
    __asm volatile("fence");
    POWER = 0x7777;
    for (;;) {}
}
_Noreturn void board_exit(bool ok) {
    __asm volatile("fence");
    POWER = ok ? 0x5555 : 1u << 16 | 0x3333;
    for (;;) {}
}

bool board_entropy(void *buf, size_t len) { /* not used in QEMU */
    (void)buf, (void)len;
    return false;
}

/* The board has no watchdog, so tools/qemu.py plugs one in: an Intel 6300ESB on the PCI bus. It has two stages of 2 s, and the second one resets. */
#define PCI_CONFIG 0x30000000u /* 4 KB for each function; 8 of them for each of 32 devices */
#define PCI_MEMORY 0x40000000u
static uint32_t wdog; /* its registers, once found */
static void wdog_unlock(void) {
    REG16(wdog + 0xC) = 0x80;
    REG16(wdog + 0xC) = 0x86;
}
void board_watchdog_feed(void) {
    if (!wdog) return;
    uint32_t before; /* a task switch in between would spoil the unlocking */
    __asm volatile("csrrci %0, mstatus, 8" : "=r"(before));
    wdog_unlock();
    REG16(wdog + 0xC) = 0x100;
    __asm volatile("csrs mstatus, %0" :: "r"(before & 8));
}
void board_watchdog_start(void) {
    for (uint32_t n = 0; n < 32; n++) {
        uint32_t config = PCI_CONFIG + (n << 15);
        if (REG(config) != 0x25AB8086) continue;
        REG(config + 0x10) = PCI_MEMORY;
        REG16(config + 4) = 2;     /* memory on */
        REG16(config + 0x60) = 3;  /* milliseconds, no interrupt in between */
        wdog = PCI_MEMORY;
        for (uint32_t stage = 0; stage < 2; stage++) {
            wdog_unlock();
            REG(wdog + 4 * stage) = 2000;
        }
        board_watchdog_feed();
        REG8(config + 0x68) = 2;   /* go */
        return;
    }
    kprintf("board: no watchdog: start QEMU with -device i6300esb\n");
    board_exit(false);
}

uint32_t flash_power_cut_after;
bool flash_erase(uint32_t addr, uint32_t size) {
    uint32_t unit = addr >= SLOT_ADDR ? SLOT_SIZE : SECTOR_SIZE;
    if (!flash_may_change(addr, size) || addr % unit || size % unit) return false;
    board_watchdog_feed();
    for (uint32_t i = 0; i < size; i += 4) REG(addr + i) = 0xFFFFFFFFu;
    return true;
}
bool flash_program(uint32_t addr, const void *src, uint32_t size) {
    const uint32_t *s = src;
    if (!flash_may_change(addr, size)) return false;
    board_watchdog_feed();
    for (uint32_t i = 0; i < size; i += 4, s++) {
        for (uint32_t k = 0; FLASH_WRITE_SIZE > 4 && i % FLASH_WRITE_SIZE == 0 && k < FLASH_WRITE_SIZE; k += 4) {
            if (REG(addr + i + k) == UINT32_MAX) continue; /* like a flash with ECC: only blank units take anything */
            kprintf("flash: programming unerased unit %x\n", addr + i);
            board_exit(false);
        }
        if ((REG(addr + i) & *s) != *s) {
            kprintf("flash: programming unerased word %x\n", addr + i);
            board_exit(false);
        }
        REG(addr + i) = *s;
        if (flash_power_cut_after > 1) flash_power_cut_after--;
        else if (flash_power_cut_after && (i + 4) % FLASH_WRITE_SIZE == 0) {
            flash_power_cut_after = 0;
            kprintf("test: power cut at %x\n", addr + i);
            board_reset();
        }
    }
    __asm volatile("fence\n fence.i"); /* the processor may have fetched instructions from here before */
    return true;
}
