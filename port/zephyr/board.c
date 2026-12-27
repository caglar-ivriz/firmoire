/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* What the firmware needs from a board (port/common/board_api.h), on Zephyr's own drivers. */
#include <zephyr/cache.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/entropy.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/fatal.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/barrier.h>
#include <zephyr/sys/reboot.h>
#include <string.h>

/* Zephyr's functions, before board.h takes their names for ours */
#if DT_HAS_CHOSEN(zephyr_flash_controller) && !defined(CONFIG_QEMU_TARGET)
static const struct device *const flash = DEVICE_DT_GET(DT_CHOSEN(zephyr_flash_controller));
static bool chip_erase(uint32_t offset, uint32_t size) { return flash_erase(flash, (off_t)offset, size) == 0; }
#define HAS_FLASH 1
#endif
#include "board.h"
#ifdef BOARD_HAS_LCD_MEMORY
#include "lcd.h"
#endif
#ifdef SLOTS_IN_QSPI
#include "../stm32f746/qspi.h"
#endif

static const struct device *const console = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));
static const struct device *const watchdog = DEVICE_DT_GET(DT_ALIAS(watchdog0));

/* --- serial port --- */
static uint8_t rx[2048];
static volatile uint32_t rx_in, rx_out;
static void receive(const struct device *dev, void *unused) {
    ARG_UNUSED(unused);
    uart_irq_update(dev);
    while (uart_irq_rx_ready(dev) > 0) {
        if (rx_in - rx_out == sizeof rx) { /* full: in the simulator, the sender waits */
            uart_irq_rx_disable(dev);
            return;
        }
        if (uart_fifo_read(dev, &rx[rx_in % sizeof rx], 1) == 1) rx_in++;
        uart_irq_update(dev);
    }
}
int board_getc(void) {
    if (rx_in == rx_out) return -1;
    uint8_t c = rx[rx_out % sizeof rx];
    if (rx_in - rx_out++ == sizeof rx) uart_irq_rx_enable(console);
    return c;
}
void board_putc(char c) { uart_poll_out(console, (uint8_t)c); }

void board_init(void) { /* Zephyr has set up everything else */
    uart_irq_callback_user_data_set(console, receive, NULL);
    uart_irq_rx_enable(console);
#ifdef SLOTS_IN_QSPI
    if (!qspi_init()) {
        kprintf("board: no external flash\n");
        board_exit(false);
    }
#endif
}
_Noreturn void board_reset(void) {
    k_busy_wait(300); /* the last two characters */
    sys_reboot(SYS_REBOOT_COLD);
    CODE_UNREACHABLE;
}
_Noreturn void board_exit(bool ok) {
    irq_lock();
#ifdef CONFIG_QEMU_TARGET /* semihosting: SYS_EXIT */
    register uint32_t r0 __asm__("r0") = 0x18;
    register uint32_t r1 __asm__("r1") = ok ? 0x20026 : 0x20023;
    __asm__ volatile("bkpt 0xab" : : "r"(r0), "r"(r1) : "memory");
#else
    board_watchdog_feed();
    kprintf("\n=== EXIT %d ===\n", ok ? 0 : 1); /* read by tools/board.py */
#endif
    for (;;) board_watchdog_feed();
}

/* --- faults --- */
_Noreturn void os_failed(const char *why, void *task) __attribute__((weak)); /* include/osal.h */
#ifdef CONFIG_FIRMOIRE_PROTECT
bool os_zephyr_fault(unsigned int reason, const struct arch_esf *esf) __attribute__((weak)); /* osal/zephyr.c */
#endif
/* For include/firmoire_crash.h. esf: NULL if nothing is known */
static void record(unsigned int reason, const struct arch_esf *esf) {
    const struct k_thread *t = k_current_get();
    uint32_t bottom = t->stack_info.start, limit = bottom + t->stack_info.size, sp = bottom;
    crash_t *c = crash_begin(k_thread_custom_data_get());
    c->cause = reason == K_ERR_STACK_CHK_FAIL ? 1u << 4 : 0;
    if (esf) {
        const struct __extra_esf_info *x = &esf->extra_info;
        const _callee_saved_t *callee = x->callee;
        c->cause |= x->cfsr;
        c->address = x->cfsr >> 7 & 1 ? x->mmfar : x->bfar;
        crash_know_arm(c, (const uint32_t *)esf, callee ? &callee->v1 : NULL, x->exc_return);
        uint32_t frame = x->exc_return & 4 && callee ? callee->psp : x->msp; /* esf is a copy: this is where it was */
        crash_know(c, CRASH_SP, c->reg[CRASH_SP] - (uint32_t)esf + frame);
        if (c->reg[CRASH_SP] - bottom < limit - bottom) sp = c->reg[CRASH_SP];
    }
    crash_end(c, sp, limit);
}
void k_sys_fatal_error_handler(unsigned int reason, const struct arch_esf *esf) {
    record(reason, esf);
#ifdef CONFIG_FIRMOIRE_PROTECT
    if (os_zephyr_fault && os_zephyr_fault(reason, esf)) return; /* only that task ends */
#endif
    if (reason == K_ERR_STACK_CHK_FAIL && os_failed) os_failed("stack overflow", k_thread_custom_data_get());
    fault_report(true);
}

/* --- watchdog --- */
static int channel = -1;
void board_watchdog_start(void) {
    const struct wdt_timeout_cfg config = {.window.max = 8000, .flags = WDT_FLAG_RESET_SOC};
    channel = wdt_install_timeout(watchdog, &config);
    if (channel < 0 || wdt_setup(watchdog, WDT_OPT_PAUSE_HALTED_BY_DBG)) kprintf("board: no watchdog\n");
}
void board_watchdog_feed(void) {
    if (channel >= 0) wdt_feed(watchdog, channel);
}

/* --- flash --- */
uint32_t flash_power_cut_after;
#if defined CONFIG_FIRMOIRE_PROTECT && defined CONFIG_ARMV8_M_MAINLINE
BUILD_ASSERT(!IS_ENABLED(CONFIG_MPU_ALLOW_FLASH_WRITE), "on an ARMv8-M it lets the tasks write, too");
#endif
#ifndef HAS_FLASH /* The simulator has RAM there. On an ARMv8-M the MPU makes it read-only, but the same memory is also at 0, only for privileged code */
#define WRITABLE(addr) ((void *)(IS_ENABLED(CONFIG_ARMV8_M_MAINLINE) ? (addr) & 0x0FFFFFFFu : (addr)))
static void simulated_program(uint32_t addr, const void *src, uint32_t size) {
    for (uint32_t i = 0; FLASH_WRITE_SIZE > 4 && i < size; i += 4) {
        if (*(volatile uint32_t *)(addr + i) == UINT32_MAX) continue; /* as in port/qemu_mps2/board.c */
        kprintf("flash: programming unerased unit %x\n", addr + i);
        board_exit(false);
    }
    memcpy(WRITABLE(addr), src, size);
}
#endif
/* Drivers differ in how much of this they do themselves. */
static void forget_cached(uint32_t addr, uint32_t size) {
    sys_cache_data_invd_range((void *)addr, size);
    sys_cache_instr_invd_range((void *)addr, size);
    barrier_dsync_fence_full();
    barrier_isync_fence_full();
}
bool flash_erase(uint32_t addr, uint32_t size) {
    uint32_t unit = addr >= SLOT_ADDR ? SLOT_SIZE : SECTOR_SIZE;
    if (!flash_may_change(addr, size) || addr % unit || size % unit) return false;
#ifdef SLOTS_IN_QSPI
    if (addr >= SLOT_ADDR) return qspi_erase(addr, size);
#endif
    bool ok = true;
    for (uint32_t done = 0; ok && done < size; done += unit) {
        board_watchdog_feed();
#ifdef HAS_FLASH
        ok = chip_erase(addr + done - DT_REG_ADDR(DT_CHOSEN(zephyr_flash)), unit);
#else
        memset(WRITABLE(addr + done), 0xFF, unit);
#endif
    }
    forget_cached(addr, size);
    return ok;
}
bool flash_program(uint32_t addr, const void *src, uint32_t size) {
    if (!flash_may_change(addr, size)) return false;
    board_watchdog_feed();
    bool cut = flash_power_cut_after && flash_power_cut_after <= size / 4;
    if (cut) size = (flash_power_cut_after * 4 + FLASH_WRITE_SIZE - 1) / FLASH_WRITE_SIZE * FLASH_WRITE_SIZE;
    else if (flash_power_cut_after) flash_power_cut_after -= size / 4;
#ifdef SLOTS_IN_QSPI
    bool ok = addr >= SLOT_ADDR ? qspi_program(addr, src, size) :
        flash_write(flash, (off_t)(addr - DT_REG_ADDR(DT_CHOSEN(zephyr_flash))), src, size) == 0;
#elif defined HAS_FLASH
    bool ok = flash_write(flash, (off_t)(addr - DT_REG_ADDR(DT_CHOSEN(zephyr_flash))), src, size) == 0;
#else
    simulated_program(addr, src, size);
    bool ok = true;
#endif
    forget_cached(addr, size);
    ok = ok && !memcmp((const void *)addr, src, size); /* not every driver checks */
    if (cut) {
        kprintf("test: power cut at %x\n", addr + size - 4);
        board_reset();
    }
    return ok;
}

/* --- optional devices --- */
#ifdef BOARD_HAS_TRNG
bool board_entropy(void *buf, size_t len) {
    static const struct device *const generator = DEVICE_DT_GET(DT_CHOSEN(zephyr_entropy));
    for (uint8_t *p = buf; len;) {
        size_t n = MIN(len, 256);
        if (entropy_get_entropy(generator, p, (uint16_t)n)) return false;
        p += n, len -= n;
    }
    return true;
}
#endif
#ifdef BOARD_HAS_LED
#define LED(node) GPIO_DT_SPEC_GET(node, gpios),
static const struct gpio_dt_spec leds[] = {DT_FOREACH_CHILD(DT_COMPAT_GET_ANY_STATUS_OKAY(gpio_leds), LED)};
void board_led(unsigned index, bool on) {
    if (index < ARRAY_SIZE(leds)) gpio_pin_configure_dt(&leds[index], on ? GPIO_OUTPUT_ACTIVE : GPIO_OUTPUT_INACTIVE);
}
#endif
#ifdef BOARD_HAS_TEMPERATURE
bool board_temperature(int32_t *milli_celsius) {
    static const struct device *const sensor = DEVICE_DT_GET(DT_NODELABEL(die_temp));
    struct sensor_value v;
    if (sensor_sample_fetch(sensor) || sensor_channel_get(sensor, SENSOR_CHAN_DIE_TEMP, &v)) return false;
    *milli_celsius = v.val1 * 1000 + v.val2 / 1000;
    return true;
}
#endif
#ifdef BOARD_HAS_LCD_MEMORY
static const struct device *const display = DEVICE_DT_GET(DT_CHOSEN(zephyr_display));
static enum { NO_DISPLAY, NATIVE, SWAPPED } pixels; /* swapped: displays that get the high byte first, over SPI */
static void write_pixels(int x, int y, int w, int h, const uint16_t *p) {
    const struct display_buffer_descriptor d = {.buf_size = (uint32_t)(w * h * 2), .width = (uint16_t)w, .height = (uint16_t)h, .pitch = (uint16_t)w};
    display_write(display, (uint16_t)x, (uint16_t)y, &d, p);
}
void lcd_draw(int x, int y, int w, int h, const uint16_t *rgb565) {
    static uint16_t line[LCD_WIDTH];
    if (pixels == NATIVE) write_pixels(x, y, w, h, rgb565);
    for (; pixels == SWAPPED && h > 0; h--, y++) {
        for (int i = 0; i < w; i++) line[i] = __builtin_bswap16(*rgb565++);
        write_pixels(x, y, w, 1, line);
    }
}
void lcd_init(void) {
    static const uint16_t black[LCD_WIDTH];
    struct display_capabilities c;
    if (device_is_ready(display)) {
        display_get_capabilities(display, &c);
        if (c.x_resolution == LCD_WIDTH && c.y_resolution == LCD_HEIGHT)
            pixels = c.current_pixel_format == PIXEL_FORMAT_RGB_565 ? NATIVE : c.current_pixel_format == PIXEL_FORMAT_RGB_565X ? SWAPPED : NO_DISPLAY;
    }
    if (!pixels) {
        kprintf("board: the display does not work as RGB565, %u x %u\n", LCD_WIDTH, LCD_HEIGHT);
        return;
    }
    for (int y = 0; y < LCD_HEIGHT; y++) lcd_draw(0, y, LCD_WIDTH, 1, black);
    display_blanking_off(display);
}
void lcd_service(void) {}
#endif
