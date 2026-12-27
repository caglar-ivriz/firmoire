/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* A project outside this repository: nothing from port/ or firmware/. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "counter_module.h"
#include "firmoire_loader.h"
#include "package.h" /* unsigned char package[] and bad[], made from the .emod file */

#define REG(a) (*(volatile uint32_t *)(a))
extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _estack;

static void put(const char *s) {
    for (; *s; s++) {
        while (REG(0x40004004) & 1) {}
        REG(0x40004000) = (uint32_t)*s;
    }
}
void kprintf(const char *fmt, ...) {
    char line[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    put(line);
}
bool flash_erase(uint32_t addr, uint32_t size) {
    memset((void *)addr, 0xFF, size);
    return true;
}
bool flash_program(uint32_t addr, const void *src, uint32_t size) {
    memcpy((void *)addr, src, size);
    return true;
}
_Noreturn void board_reset(void) {
    REG(0xE000ED0C) = 0x05FA0004;
    for (;;) {}
}
static _Noreturn void leave(bool good) {
    register uint32_t r0 __asm("r0") = 0x18, r1 __asm("r1") = good ? 0x20026 : 0x20023;
    __asm volatile("bkpt 0xab" : : "r"(r0), "r"(r1));
    for (;;) {}
}

static void log_msg(const char *m) { kprintf("module: %s\n", m); }
static void *mutex_create(void) { return (void *)1; }
static void mutex_noop(void *m) { (void)m; }
static uint32_t uptime_ms(void) { return 0; }
static int64_t unix_time(void) { return 0; }
static int entropy(void *buf, size_t len) { (void)buf, (void)len; return -1; }
static const core_api_t api = {
    .size = sizeof api, .log = log_msg, .calloc = calloc, .free = free,
    .mutex_create = mutex_create, .mutex_destroy = mutex_noop,
    .mutex_lock = mutex_noop, .mutex_unlock = mutex_noop,
    .uptime_ms = uptime_ms, .unix_time = unix_time, .entropy = entropy, .find_module = module_find,
};

int main(void) {
    REG(0x40004010) = 16; /* UART: baud rate divider, transmitter on */
    REG(0x40004008) = 1;
    registry_load(1);
    if (module_install((uint32_t)bad) == INSTALL_OK) leave(false);
    if (module_install((uint32_t)package) == INSTALL_OK) board_reset();
    const module_entry_t *m = module_start(MODULE_ID_COUNTER, &api);
    if (!m) leave(false);
    int sum = ((const counter_api_t *)m->exports)->apply(COUNTER_ADD, 5);
    module_confirm(MODULE_ID_COUNTER);
    kprintf("standalone: %d\n", sum);
    leave(sum == 105);
}

static void reset_handler(void) {
    for (uint32_t *s = &_sidata, *d = &_sdata; d < &_edata;) *d++ = *s++;
    for (uint32_t *d = &_sbss; d < &_ebss;) *d++ = 0;
    leave(main());
}
static void fault(void) {
    put("FAULT\n");
    leave(false);
}
__attribute__((section(".vectors"), used)) static void (*const vectors[7])(void) = {
    (void (*)(void))&_estack, reset_handler, fault, fault, fault, fault, fault,
};
