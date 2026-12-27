/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Example module. It deliberately uses the constructs that need relocation:
 * globals, pointers in initialized data, const function tables, callbacks. */
#include "firmoire_abi.h"
#include "counter_module.h"

#ifndef SCALE
#define SCALE 1
#endif

static int total = 100;               /* .data */
/* volatile: otherwise GCC folds these away and .data has nothing to relocate */
static int *volatile total_ptr = &total;       /* RAM pointer inside .data */
static const char *volatile label = "counter"; /* flash pointer inside .data */
static int tick_count;                /* .bss */
static const core_api_t *core;

static int op_add(int v) { return *total_ptr += v * SCALE; }
static int op_sub(int v) { return *total_ptr -= v * SCALE; }
static int (*const ops[])(int) = { op_add, op_sub }; /* flash pointers in flash */

static void on_tick(void *ctx) { ++*(int *)ctx; }

static int apply(unsigned op, int v) {
#ifdef CRASH_IN_USE
    if (*total_ptr >= 103) __builtin_trap();
#endif
    return op < sizeof ops / sizeof ops[0] ? ops[op](v) : -1;
}
static int ticks(void) { return tick_count; }
static const char *name(void) { return label; }

static int init(const core_api_t *api) {
#ifdef CRASH_IN_INIT
    __builtin_trap();
#endif
#ifdef HANG_IN_INIT
    for (;;) {}
#endif
#ifdef FAIL_INIT
    return -1;
#endif
    core = api;
    core->log("counter: init");
    return 0;
}
static void deinit(void) {}
static void get_tick(void (**fn)(void *), void **ctx) { *fn = on_tick; *ctx = &tick_count; }

static const counter_api_t exports = { sizeof exports, apply, ticks, name, get_tick };
const module_entry_t module_entry = { init, deinit, &exports };
