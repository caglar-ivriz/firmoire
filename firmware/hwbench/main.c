/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Real flash, loader and random generator timings. Hardware only.
 * Uses the last slot and the registry: run it on a board without modules. */
#include <stdlib.h>
#include <string.h>
#include "chip.h"
#include "board.h"
#include "firmoire_loader.h"
#include "mbedtls_module.h"

static bool ok = true;
static volatile uint32_t ms;
void SysTick_Handler(void);
void SysTick_Handler(void) { ms++; }

static uint32_t t0, ms0;
static void start(void) { ms0 = ms; t0 = DWT->CYCCNT; }
static void stop(const char *what) {
    uint32_t us = (DWT->CYCCNT - t0) / (CPU_HZ / 1000000u), ticks = ms - ms0;
    kprintf("%s: %u us, %u of %u SysTicks handled\n", what, us, ticks, us / 1000);
}
static void check(bool good, const char *what) {
    if (good) return;
    ok = false;
    kprintf("FAIL: %s\n", what);
}

static void log_msg(const char *m) { kprintf("module: %s\n", m); }
static void *mutex_create(void) { return (void *)1; }
static void mutex_noop(void *m) { (void)m; }
static uint32_t uptime_ms(void) { return ms; }
static int64_t unix_time(void) { return 0; }
static int entropy(void *buf, size_t len) { return board_entropy(buf, len) ? 0 : -1; }
static const core_api_t api = {
    .size = sizeof api, .log = log_msg, .calloc = calloc, .free = free,
    .mutex_create = mutex_create, .mutex_destroy = mutex_noop,
    .mutex_lock = mutex_noop, .mutex_unlock = mutex_noop,
    .uptime_ms = uptime_ms, .unix_time = unix_time, .entropy = entropy,
    .find_module = module_find,
};

static uint32_t buf[16384]; /* 64 KB */

static void bench_flash(void) {
    uint32_t slot = SLOT_ADDR + (SLOT_COUNT - 1) * SLOT_SIZE;
    check(flash_erase(slot, SLOT_SIZE), "erase");
    start(); check(flash_erase(slot, SLOT_SIZE), "erase"); stop("erase a slot, blank");
    memset(buf, 0, sizeof buf);
    start(); check(flash_program(slot, buf, sizeof buf), "program"); stop("program 64 KB");
    for (uint32_t i = 1; i < SLOT_SIZE / sizeof buf; i++) check(flash_program(slot + i * sizeof buf, buf, sizeof buf), "program");
    check(*(volatile uint32_t *)(slot + SLOT_SIZE - 4) == 0, "programmed data visible");
    start(); check(flash_erase(slot, SLOT_SIZE), "erase"); stop("erase a slot, all zero");
    bool blank = true;
    for (uint32_t i = 0; i < SLOT_SIZE; i += 4) blank &= *(volatile uint32_t *)(slot + i) == UINT32_MAX;
    check(blank, "erased data visible");
    start(); check(flash_erase(REGISTRY_ADDR, SECTOR_SIZE), "erase"); stop("erase 32 KB");
    check(!flash_erase(0x08000000u, SECTOR_SIZE) && !flash_program(0x08020000u, buf, 4), "driver protects the firmware");
}

/* Other code at an address that ran before, without a reset in between. */
static void check_new_code(void) {
    uint32_t slot = SLOT_ADDR + (SLOT_COUNT - 1) * SLOT_SIZE, results = 0;
    for (uint32_t n = 1; n <= 4; n++) {
        const uint32_t code[8] = {0x47702000u | n}; /* movs r0, #n; bx lr */
        check(flash_erase(slot, SLOT_SIZE) && flash_program(slot, code, sizeof code), "program code");
        results = results * 10 + ((uint32_t (*)(void))(slot | 1))();
    }
    kprintf("new code at the same address: %u\n", results);
    check(results == 1234, "old instructions ran");
}

static void bench_random(void) {
    start(); check(board_entropy(buf, sizeof buf), "random generator"); stop("64 KB of random numbers");
    uint32_t ones = 0, repeats = 0, bytes[256] = {0}, worst = 0;
    for (uint32_t i = 0; i < 16384; i++) {
        ones += (uint32_t)__builtin_popcount(buf[i]);
        repeats += i && buf[i] == buf[i - 1];
        for (int b = 0; b < 32; b += 8) bytes[buf[i] >> b & 255]++;
    }
    for (int i = 0; i < 256; i++) {
        uint32_t d = bytes[i] > 256 ? bytes[i] - 256 : 256 - bytes[i];
        if (d > worst) worst = d;
    }
    kprintf("random: %u of 524288 bits set, byte counts within %u of 256\n", ones, worst);
    /* limits are about 6 standard deviations: this finds a broken source, not a weak one */
    check(ones > 262144 - 2200 && ones < 262144 + 2200 && !repeats && worst < 96, "random numbers look broken");
}

int main(void) {
    __attribute__((section(".noinit"))) static uint32_t phase;
    board_init();
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    *(volatile uint32_t *)0xE0001FB0u = 0xC5ACCE55u; /* unlock, on Cortex-M7 */
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    SysTick_Config(CPU_HZ / 1000);
    registry_load(1);
    if (phase != 0xB007u) {
        bench_flash();
        check_new_code();
        bench_random();
        if (!ok) board_exit(false);
        registry_load(1);
        start();
        check(module_install(STAGING_ADDR) == INSTALL_OK, "install");
        stop("install mbedTLS");
        phase = 0xB007u;
        board_reset();
    }
    phase = 0;
    start();
    const module_entry_t *m = module_start(MODULE_ID_MBEDTLS, &api);
    stop("start mbedTLS, first time");
    check(m != NULL, "start");
    if (m) module_confirm(MODULE_ID_MBEDTLS);
    static uint32_t phrase[256];
    start();
    for (int i = 0; m && i < 100; i++) ((const mbedtls_api_t *)m->exports)->sha256(phrase, sizeof phrase, (uint8_t *)phrase);
    stop("100 KB of SHA-256");
    kprintf("hwbench: done\n");
    board_exit(ok);
}
