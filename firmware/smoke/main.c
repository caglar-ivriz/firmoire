/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Smallest firmware that installs and calls the mbedTLS module. */
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "firmoire_loader.h"
#include "mbedtls_module.h"

static void log_msg(const char *m) { kprintf("module: %s\n", m); }
static void *mutex_create(void) { return (void *)1; }
static void mutex_noop(void *m) { (void)m; }
static uint32_t uptime_ms(void) { return 0; }
static int64_t unix_time(void) { return 0; } /* no clock: TLS would reject every certificate */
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
    if (module_install(STAGING_ADDR) == INSTALL_OK) board_reset();

    const module_entry_t *m = module_start(MODULE_ID_MBEDTLS, &api);
    if (!m) board_exit(false);
    const mbedtls_api_t *tls = m->exports;
    uint8_t h[32];
    int r = tls->sha256("abc", 3, h);
    kprintf("%s sha256(abc)=%d %x...%x\n", tls->version(), r, h[0], h[31]);
    bool ok = r == 0 && h[0] == 0xba && h[31] == 0xad;
    if (ok) module_confirm(MODULE_ID_MBEDTLS);
    board_exit(ok);
}
