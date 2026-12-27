/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* An update that hangs in init() must be rolled back by the watchdog. */
#include "board.h"
#include "counter_module.h"
#include "firmoire_loader.h"

static void api_log(const char *msg) { kprintf("module: %s\n", msg); }
static const core_api_t api = { .size = sizeof api, .log = api_log };

int main(void) {
    board_init();
    kprintf("--- boot ---\n");
    board_watchdog_start();
    registry_load(1);
    const module_entry_t *m = module_start(MODULE_ID_COUNTER, &api);
    if (m) {
        const counter_api_t *c = m->exports;
        kprintf("app: add=%d\n", c->apply(COUNTER_ADD, 5));
        module_confirm(MODULE_ID_COUNTER);
    }
    for (uint32_t i = 0; i < 2; i++)
        if (module_install(STAGING_ADDR + i * STAGING_SIZE) == INSTALL_OK) board_reset();
    kprintf("core: done\n");
    board_exit(m != NULL);
}
