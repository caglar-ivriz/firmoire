/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Runs a module written in C++. */
#include <stdlib.h>
#include "board.h"
#include "firmoire_loader.h"
#include "greeter_module.h"

static int blocks;
static void *counted_calloc(size_t n, size_t size) { blocks++; return calloc(n, size); }
static void counted_free(void *p) { blocks -= p != NULL; free(p); }
static const core_api_t api = { .size = sizeof api, .calloc = counted_calloc, .free = counted_free, .find_module = module_find };

int main(void) {
    board_init();
    kprintf("--- boot ---\n");
    registry_load(1);
    if (module_install(STAGING_ADDR) == INSTALL_OK) board_reset();
    const module_entry_t *m = module_start(MODULE_ID_GREETER, &api);
    if (!m) board_exit(false);
    const greeter_api_t *g = m->exports;
    char text[32];
    for (unsigned i = 0; i <= g->languages(); i++) {
        int n = g->greet(i, "board", text, sizeof text);
        kprintf("app: %d %s\n", n, n < 0 ? "no such language" : text);
    }
    module_confirm(MODULE_ID_GREETER);
    kprintf("app: %d blocks left\n", blocks);
    board_exit(blocks == 0);
}
