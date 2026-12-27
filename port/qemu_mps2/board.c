/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include <board.h> /* of the port that is built: port/qemu_an505 uses this file as well */

#define REG(a) (*(volatile uint32_t *)(a))
#define NVIC(offset) REG(0xE000E000u + (offset) + UART0_IRQ / 32 * 4) /* the register with its interrupt */

void board_init(void) {
    REG(UART0 + 0x10) = 16; /* BAUDDIV */
    REG(UART0 + 0x08) = 0xB; /* TX, RX and RX interrupt enable */
    NVIC(0x100) = 1u << UART0_IRQ % 32; /* enable */
}
void board_early_init(void) {
#ifdef __ARM_FP
    REG(0xE000ED88) |= 15u << 20; /* FPU on */
    __asm volatile("dsb\n isb");
#endif
}
void board_putc(char c) {
    while (REG(UART0 + 4) & 1) {}
    REG(UART0) = (uint32_t)c;
}
/* The UART holds one byte, so an interrupt collects the input. While the buffer is full,
 * the simulator waits: nothing gets lost. */
static volatile uint8_t rx[2048];
static volatile uint32_t rx_in, rx_out;
void UART0_Handler(void);
void UART0_Handler(void) {
    REG(UART0 + 0x0C) = 2;
    while (REG(UART0 + 4) & 2) {
        if (rx_in - rx_out == sizeof rx) {
            REG(UART0 + 0x08) = 3; /* board_getc() switches it on again */
            return;
        }
        rx[rx_in % sizeof rx] = (uint8_t)REG(UART0);
        rx_in++;
    }
}
int board_getc(void) {
    if (rx_in == rx_out) return -1;
    uint8_t c = rx[rx_out % sizeof rx];
    rx_out++;
    if (REG(UART0 + 0x08) == 3) { /* the interrupt only comes for a new byte */
        REG(UART0 + 0x08) = 0xB;
        NVIC(0x200) = 1u << UART0_IRQ % 32; /* pending */
    }
    return c;
}
_Noreturn void board_reset(void) {
    __asm volatile("dsb");
    REG(0xE000ED0C) = 0x05FA0004; /* AIRCR.SYSRESETREQ */
    __asm volatile("dsb");
    for (;;) {}
}
_Noreturn void board_exit(bool ok) { /* semihosting SYS_EXIT */
    register uint32_t r0 __asm("r0") = 0x18;
    register uint32_t r1 __asm("r1") = ok ? 0x20026 : 0x20023;
    __asm volatile("bkpt 0xab" : : "r"(r0), "r"(r1) : "memory");
    for (;;) {}
}

bool board_entropy(void *buf, size_t len) { /* none in QEMU */
    (void)buf, (void)len;
    return false;
}

/* CMSDK watchdog, 4 s. It raises an NMI first, which board code treats as a fault. */
#define WDOG WATCHDOG
void board_watchdog_feed(void) { REG(WDOG + 0x0C) = 1; }
void board_watchdog_start(void) {
    REG(WDOG + 0xC00) = 0x1ACCE551; /* unlock */
    REG(WDOG + 0x00) = 4 * CPU_HZ;
    REG(WDOG + 0x08) = 3; /* interrupt, then reset */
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
#if FLASH_WRITE_SIZE > 4 /* like a flash with ECC: only blank units take anything */
        for (uint32_t k = 0; i % FLASH_WRITE_SIZE == 0 && k < FLASH_WRITE_SIZE; k += 4) {
            if (REG(addr + i + k) == UINT32_MAX) continue;
            kprintf("flash: programming unerased unit %x\n", addr + i);
            board_exit(false);
        }
#endif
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
    __asm volatile("dsb\n isb");
    return true;
}

