/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* A task that uses the library module counter. For tests/tasks.py, also in versions that damage the library. */
#include <stddef.h>
#include "firmoire_abi.h"
#include "task_module.h"
#include "counter_module.h"

#ifndef NAME
#define NAME "tally"
#endif
extern const module_need_t module_needs[];
const module_need_t module_needs[] = {{MODULE_ID_COUNTER, 1},
#ifdef NEEDS_TWO
    {2, 1},
#endif
    {0, 0}};

static const core_api_t *core;
static const counter_api_t *counter;

static void print(const char *text, int value) {
    char s[48], digits[10];
    uint32_t at = 0, n = 0, v = (uint32_t)value;
    while (*text) s[at++] = *text++;
    do digits[n++] = (char)('0' + v % 10); while (v /= 10);
    while (n) s[at++] = digits[--n];
    s[at] = 0;
    core->log(s);
}
#ifdef DAMAGE_AFTER
static void damage(void) {
    void (*tick)(void *);
    void *variable; /* tick_count, two words behind a pointer of the library */
    counter->get_tick(&tick, &variable);
#ifdef __riscv
    ((volatile uint32_t *)variable)[-2] = 0x2FFFFFF0; /* no memory there; 0x3FFFFFF0 is a PCI bus */
#else
    ((volatile uint32_t *)variable)[-2] = 0x3FFFFFF0; /* no memory there on any of our chips; a Cortex-M4 can read 0xFFFFFFF0 */
#endif
    core->log("has damaged the library");
}
#endif
static void run(const task_services_t *os) {
    print("starts at ", counter->apply(COUNTER_ADD, 0)); /* 100, or something of the last user is left */
    if (core->find_module(MODULE_ID_COUNTER + 1, 1)) core->log("got a library that it does not need");
    for (uint32_t n = 0; os->sleep(200); n++) {
#ifdef DAMAGE_AFTER
        if (n == DAMAGE_AFTER) damage();
#endif
        int total = counter->apply(COUNTER_ADD, 1);
        if (n % 5 == 4) print("total ", total);
    }
}
static int init(const core_api_t *api) {
    core = api;
    counter = core->find_module(MODULE_ID_COUNTER, 1);
    return counter ? 0 : -1;
}
static void deinit(void) {}
static const task_module_t exports = {
    .size = sizeof exports, .services = offsetof(task_services_t, led), .name = NAME, .stack = 1024, .priority = 2, .busy_ms = 500, .run = run,
};
const module_entry_t module_entry = { init, deinit, &exports };
