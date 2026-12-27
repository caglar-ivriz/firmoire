/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* What every port provides. Included by its board.h, after the memory map:
 *   SECTOR_SIZE     erase unit of the registry
 *   REGISTRY_ADDR   two sectors, erased separately
 *   SLOT_ADDR, SLOT_SIZE, SLOT_COUNT   contiguous; each slot must start on an
 *                   erase boundary and share no erase unit with anything else. Modules may
 *                   be larger than a slot. How many: see GUIDE.md. At most 255
 *   REMOVED_COUNT   optional: how many removed modules the registry remembers, 16 if not set
 *   STAGING_ADDR, STAGING_SIZE, STAGING_COUNT   memory-mapped packages
 *   MODRAM_ADDR, MODRAM_SIZE   RAM for modules
 *   CPU_HZ */
#ifndef BOARD_API_H
#define BOARD_API_H
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void board_early_init(void);        /* before .data and .bss are set up */
void board_init(void);              /* clocks, UART */
void board_putc(char c);
int board_getc(void);               /* -1 if nothing has arrived */
_Noreturn void board_reset(void);   /* .noinit variables must survive */
_Noreturn void board_exit(bool ok); /* end of a test run */

/* The processor's own timer calls SysTick_Handler() this often. For firmware without an RTOS, which has its own way. */
void SysTick_Handler(void);
#if defined __riscv /* port/common/startup.c */
void board_tick_start(uint32_t hz);
uint32_t board_tick_left(void); /* clock cycles until the next one */
void board_interrupt(void);     /* the port provides this, for interrupts of devices */
static inline void board_interrupts_off(void) { __asm volatile("csrci mstatus, 8"); }
#elif defined __arm__
static inline void board_tick_start(uint32_t hz) {
    volatile uint32_t *systick = (volatile uint32_t *)0xE000E010u;
    systick[1] = CPU_HZ / hz - 1;
    systick[2] = 0;
    systick[0] = 7;
}
static inline uint32_t board_tick_left(void) { return *(volatile uint32_t *)0xE000E018u; }
static inline void board_interrupts_off(void) { __asm volatile("cpsid i"); }
#endif

/* Ports with a hardware generator define BOARD_HAS_TRNG. Not for ISRs or
 * overlapping calls. Returns false if the hardware reports a fault. */
bool board_entropy(void *buf, size_t len);

/* Ports with LEDs define BOARD_HAS_LED as their number. Others are ignored. */
void board_led(unsigned index, bool on);

/* Ports with a temperature sensor in the chip define BOARD_HAS_TEMPERATURE. Not for overlapping calls. */
bool board_temperature(int32_t *milli_celsius);

/* Ports with a touch panel define BOARD_HAS_TOUCH. */
bool touch_init(void); /* after board_init(). False: the controller does not answer */
/* True while the screen is touched; then x and y are set, in pixels. Takes 0.1 to 0.4 ms. */
bool touch_read(int *x, int *y);

/* Resets the device unless fed. Start it before module_start(), so that a module
 * that hangs is rolled back. Cannot be stopped. The flash driver feeds it before
 * every operation, because an erase can stall the CPU for a second. */
void board_watchdog_start(void);
void board_watchdog_feed(void);

/* Firmware may define this, to remember in .noinit which module crashed. Called right before the reset. */
void board_fault_in_module(uint32_t id, uint32_t version) __attribute__((weak));

/* Prints what crash_end() has just stored, and the module, then resets. readable: false if it happened during an interrupt or another fault */
_Noreturn void fault_report(bool readable);

/* Variables that keep their value over a reset. A port may choose another section, before it includes this. */
#ifndef BOARD_KEPT
#define BOARD_KEPT __attribute__((section(".noinit")))
#endif

#include "firmoire_crash.h"
void kprintf(const char *fmt, ...); /* %s %d %u %x %% */
void kvprintf(const char *fmt, va_list ap);

/* What the flash writes at once: 4, 8, 16 or 32 bytes. Chips whose flash has ECC need more than 4; board.h says so. The loader then writes each
 * such unit only once after an erase, and starts at a multiple of it. A unit that was interrupted by a power cut may read as anything. But reading
 * it must not stop the firmware: many of these chips raise an NMI or a bus fault, which the port has to acknowledge and return from. */
#ifndef FLASH_WRITE_SIZE
#define FLASH_WRITE_SIZE 4u
#endif
/* Blocking; whole units only. Return false on a hardware error. After a call,
 * reads and instruction fetches must see the new contents, so a port with caches invalidates
 * them. (A slot may have run another version since the last reset.)
 * Erase sets all bits; programming can only clear them. */
bool flash_erase(uint32_t addr, uint32_t size);
bool flash_program(uint32_t addr, const void *src, uint32_t size);
/* Every driver refuses, by returning false, to change anything but the registry and the slots. */
static inline bool flash_may_change(uint32_t addr, uint32_t size) {
    uint32_t end = addr + size;
    if (addr % FLASH_WRITE_SIZE || size % FLASH_WRITE_SIZE || end < addr) return false;
    return (addr >= REGISTRY_ADDR && end <= REGISTRY_ADDR + 2 * SECTOR_SIZE) ||
           (addr >= SLOT_ADDR && end <= SLOT_ADDR + SLOT_COUNT * SLOT_SIZE);
}
/* Test hook: reset after this many programmed words (0 = off), or after the unit that contains the last one. */
extern uint32_t flash_power_cut_after;
#endif
