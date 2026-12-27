/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* A module that uses another module. Packages: fingerprint v1 (needs mbedTLS v1),
 * mbedTLS v1, fingerprint v2 (needs mbedTLS v2), mbedTLS v2. */
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "firmoire_loader.h"
#include "fingerprint_module.h"
#include "mbedtls_module.h"

static void log_msg(const char *m) { kprintf("module: %s\n", m); }
static void *mutex_create(void) { return (void *)1; }
static void mutex_noop(void *m) { (void)m; }
static uint32_t uptime_ms(void) { return 0; }
static int64_t unix_time(void) { return 0; }
static int test_entropy(void *buf, size_t len) { /* TEST ONLY: predictable */
    memset(buf, 0x5A, len);
    return 0;
}
static const core_api_t api = {
    .size = sizeof api, .log = log_msg, .calloc = calloc, .free = free,
    .mutex_create = mutex_create, .mutex_destroy = mutex_noop,
    .mutex_lock = mutex_noop, .mutex_unlock = mutex_noop,
    .uptime_ms = uptime_ms, .unix_time = unix_time, .entropy = test_entropy,
    .find_module = module_find,
};

int main(void) {
    board_init();
    kprintf("--- boot ---\n");
    registry_load(1);
    if (module_start(MODULE_ID_MBEDTLS, &api)) module_confirm(MODULE_ID_MBEDTLS);
    const module_entry_t *m = module_start(MODULE_ID_FINGERPRINT, &api);
    if (m) {
        const fingerprint_api_t *f = m->exports;
        char text[65];
        int r = f->text("abc", 3, text);
        kprintf("app: fingerprint of abc = %d %s\n", r, r ? "" : text);
        if (!r) module_confirm(MODULE_ID_FINGERPRINT);
    }
    for (uint32_t i = 0; i < 4; i++)
        if (module_install(STAGING_ADDR + i * STAGING_SIZE) == INSTALL_OK) board_reset();
    uint32_t tls = 0, fingerprint = 0;
    module_running_version(MODULE_ID_MBEDTLS, &tls);
    module_running_version(MODULE_ID_FINGERPRINT, &fingerprint);
    kprintf("core: mbedTLS v%u, fingerprint v%u\n", tls, fingerprint);
    board_exit(tls == 2 && fingerprint == 2);
}
