/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Contains no modules: receives them over the UART while running (tools/update.py).
 * Lines starting with '@' are for that tool. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "counter_module.h"
#include "firmoire_loader.h"
#include "firmoire_update.h"
#include "mbedtls_module.h"
#include "ui.h"

static void log_msg(const char *m) { kprintf("module: %s\n", m); }
static void *mutex_create(void) { return (void *)1; }
static void mutex_noop(void *m) { (void)m; }
static uint32_t uptime_ms(void) { return 0; }
static int64_t unix_time(void) { return 0; }
static int entropy(void *buf, size_t len) {
#ifdef BOARD_HAS_TRNG
    return board_entropy(buf, len) ? 0 : -1;
#else
    memset(buf, 0x5A, len); /* TEST ONLY: predictable */
    return 0;
#endif
}
static const core_api_t api = {
    .size = sizeof api, .log = log_msg, .calloc = calloc, .free = free,
    .mutex_create = mutex_create, .mutex_destroy = mutex_noop,
    .mutex_lock = mutex_noop, .mutex_unlock = mutex_noop,
    .uptime_ms = uptime_ms, .unix_time = unix_time, .entropy = entropy,
    .find_module = module_find,
};

static bool counter_works(const void *exports) {
    const counter_api_t *c = exports;
    int sum = c->apply(COUNTER_ADD, 5);
    kprintf("app: %s: add 5 = %d\n", c->name(), sum);
    return sum > 0;
}
static bool mbedtls_works(const void *exports) {
    const mbedtls_api_t *tls = exports;
    uint8_t h[32];
    int r = tls->sha256("abc", 3, h);
    kprintf("app: %s: sha256 %s\n", tls->version(), r ? "failed" : "done");
    return r == 0 && h[0] == 0xba && h[31] == 0xad;
}
static const struct { uint32_t id; const char *name; bool (*works)(const void *exports); } modules[] = {
    {MODULE_ID_COUNTER, "counter", counter_works},
    {MODULE_ID_MBEDTLS, "mbedTLS", mbedtls_works},
};
#define MODULES (sizeof modules / sizeof modules[0])

/* The last installed package, to tell after the restart what became of it. */
#define ATTEMPT_MAGIC 0xA77E3947u
static __attribute__((section(".noinit"))) struct { uint32_t magic, id, version; } attempt;

static const char *name_of(uint32_t id) { /* NULL: not used by this firmware */
    for (uint32_t i = 0; i < MODULES; i++)
        if (modules[i].id == id) return modules[i].name;
    return NULL;
}
static void show_outcome(void) {
    char text[48], detail[64] = "Send a package with tools/update.py";
    uint32_t version;
    if (attempt.magic != ATTEMPT_MAGIC) {
        ui_message(UI_INFO, "Ready for updates", detail);
        return;
    }
    bool runs = module_running_version(attempt.id, &version);
    bool good = runs && version == attempt.version;
    snprintf(text, sizeof text, "%s v%u %s", name_of(attempt.id), (unsigned)attempt.version,
             good ? "installed" : "failed");
    if (!good && runs) snprintf(detail, sizeof detail, "It did not start properly. Went back to v%u.", (unsigned)version);
    else if (!good) snprintf(detail, sizeof detail, "It did not start properly, and there is no older version.");
    ui_message(good ? UI_GOOD : UI_WARN, text, detail);
}
static void show_transfer(const update_t *u) {
    static unsigned shown = 101;
    if (!u->total) return;
    unsigned percent = u->received * 100 / u->total;
    if (percent == shown) return;
    if (percent < shown) ui_message(UI_BUSY, "Receiving an update", "The running modules keep working.");
    shown = percent;
    ui_progress(percent);
}

int main(void) {
    static uint32_t package[STAGING_SIZE / 4];
    static update_t update;
    board_init();
    kprintf("\n--- boot ---\n");
    board_watchdog_start();
    registry_load(1);
    ui_init();
    for (uint32_t i = 0; i < MODULES; i++) ui_module(i, modules[i].name, "", UI_NONE, 0);
    for (uint32_t i = 0; i < MODULES; i++) {
        uint32_t version;
        ui_module(i, modules[i].name, "", UI_STARTING, 0);
        const module_entry_t *m = module_start(modules[i].id, &api);
        if (!m) {
            ui_module(i, modules[i].name, "", UI_NONE, 0);
            continue;
        }
        if (!modules[i].works(m->exports)) board_reset(); /* counts as a failed start */
        module_confirm(modules[i].id);
        if (module_running_version(modules[i].id, &version)) ui_module(i, modules[i].name, module_contents(modules[i].id), UI_RUNNING, version);
    }
    show_outcome();
    update_init(&update, package, sizeof package);
    kprintf("@ready\n");
    for (;;) {
        board_watchdog_feed();
        int c = board_getc();
        if (c < 0) continue;
        switch (update_feed(&update, (uint8_t)c)) {
        case UPDATE_NONE:
            show_transfer(&update);
            break;
        case UPDATE_QUERY:
            for (uint32_t i = 0; i < MODULES; i++) {
                uint32_t version;
                if (module_running_version(modules[i].id, &version)) kprintf("@module %u %u %s\n", modules[i].id, version, module_contents(modules[i].id));
            }
            kprintf("@end\n");
            break;
        case UPDATE_COMPLETE:
            if (!name_of(((const module_header_t *)package)->module_id)) { /* it would occupy a slot for nothing */
                kprintf("@refused module not used here\n");
                ui_message(UI_WARN, "Update refused", "This firmware does not use that module.");
                break;
            }
            ui_message(UI_BUSY, "Checking and installing", "Signature first. Then flash, relocations, restart.");
            switch (module_install((uint32_t)package)) {
            case INSTALL_OK:
                kprintf("@installed\n");
                attempt.magic = ATTEMPT_MAGIC;
                attempt.id = ((const module_header_t *)package)->module_id;
                attempt.version = ((const module_header_t *)package)->version;
                board_reset();
            case INSTALL_NONE:
                kprintf("@refused not newer\n");
                ui_message(UI_WARN, "Update refused", "This version is not newer, or it failed before.");
                break;
            case INSTALL_REJECTED:
                kprintf("@refused\n");
                ui_message(UI_WARN, "Update refused", "Damaged, not signed with the right key, or no room.");
                break;
            }
        }
    }
}
