/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* A task that blinks. */
#include "firmoire_abi.h"
#include "task_module.h"

#ifndef ON_MS
#define ON_MS  500
#define OFF_MS 500
#endif
#ifndef BUSY_MS
#define BUSY_MS 1000
#endif
static const core_api_t *core;
static uint32_t count;

static void run(const task_services_t *os) {
#ifdef CRASH
    os->sleep(300);
    __builtin_trap();
#endif
#ifdef HANG
    os->sleep(100);
    for (;;) {}
#endif
    bool go_on = true;
    while (go_on) {
        os->led(0, true);
        go_on = os->sleep(ON_MS);
        os->led(0, false);
        go_on = go_on && os->sleep(OFF_MS);
        if (++count % 5 == 0) core->log("blinked 5 times");
#ifdef CRASH_LATE
        if (count == 3) __builtin_trap();
#endif
#ifdef STUBBORN
        go_on = true;
#endif
    }
    core->log("ends");
}
static int init(const core_api_t *api) {
    core = api;
    return 0;
}
static void deinit(void) {}
static const task_module_t exports = {
    .size = sizeof exports, .services = offsetof(task_services_t, queue_open), .name = "blink", .stack = 1024, .priority = 2, .busy_ms = BUSY_MS, .run = run,
};
const module_entry_t module_entry = { init, deinit, &exports };
