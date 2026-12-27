/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Demo: run the module, then install the next staged package and reboot. */
#include "board.h"
#include "counter_module.h"
#include "firmoire_loader.h"

#define CUT_DONE 0xC07D07E5u
__attribute__((section(".noinit"))) static volatile uint32_t power_cut_marker;

/* The counter module only logs, so the other services are not provided. */
static void api_log(const char *msg) { kprintf("module: %s\n", msg); }
static const core_api_t api = { .size = sizeof api, .log = api_log };

int main(void) {
    board_init();
    kprintf("--- boot ---\n");
    registry_load(1);

    const module_entry_t *m = module_start(MODULE_ID_COUNTER, &api);
    if (m) {
        const counter_api_t *c = m->exports;
        void (*tick)(void *);
        void *ctx;
        c->get_tick(&tick, &ctx);
        for (int i = 0; i < 3; i++) tick(ctx);
        int a = c->apply(COUNTER_ADD, 5), b = c->apply(COUNTER_SUB, 1);
        kprintf("app: %s add=%d sub=%d ticks=%d\n", c->name(), a, b, c->ticks());
        module_confirm(MODULE_ID_COUNTER);
    } else {
        kprintf("app: no module\n");
    }

    if (power_cut_marker != CUT_DONE) { /* interrupt the very first install */
        power_cut_marker = CUT_DONE;
        flash_power_cut_after = 40;
    }
    for (uint32_t i = 0; i < STAGING_COUNT; i++)
        if (module_install(STAGING_ADDR + i * STAGING_SIZE) == INSTALL_OK) board_reset();

    kprintf("core: done\n");
    board_exit(m != NULL);
}
