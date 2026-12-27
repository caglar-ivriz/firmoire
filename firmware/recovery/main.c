/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Loader recovery test: injects failures through the entropy callback, which
 * the mbedTLS module calls from init(). One scripted action per boot. */
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "firmoire_loader.h"
#include "mbedtls_module.h"

#define MAGIC 0x7E57B007u
__attribute__((section(".noinit"))) static uint32_t magic, boot;
extern struct { uint32_t magic; } firmoire_retained; /* loader internal: cleared to fake a power cycle */

enum { OK, INIT_ERROR, CRASH } fault;

static void log_msg(const char *m) { kprintf("module: %s\n", m); }
static void *mutex_create(void) { return (void *)1; }
static void mutex_noop(void *m) { (void)m; }
static uint32_t uptime_ms(void) { return 0; }
static int64_t unix_time(void) { return 0; }
static int test_entropy(void *buf, size_t len) { /* TEST ONLY */
    if (fault == CRASH) __builtin_trap();
    memset(buf, 0x5A, len);
    return fault == INIT_ERROR ? -1 : 0;
}
static const core_api_t api = {
    .size = sizeof api, .log = log_msg, .calloc = calloc, .free = free,
    .mutex_create = mutex_create, .mutex_destroy = mutex_noop,
    .mutex_lock = mutex_noop, .mutex_unlock = mutex_noop,
    .uptime_ms = uptime_ms, .unix_time = unix_time, .entropy = test_entropy,
    .find_module = module_find,
};

static void install(int i) {
    kprintf("test: install %s\n",
            module_install(STAGING_ADDR + (uint32_t)i * STAGING_SIZE) == INSTALL_OK ? "ok" : "refused");
}
static bool start(int f) {
    fault = f;
    return module_start(MODULE_ID_MBEDTLS, &api) != NULL;
}

int main(void) {
    board_init();
    if (magic != MAGIC) { magic = MAGIC; boot = 0; }
    kprintf("--- boot %u ---\n", ++boot);
    if (boot == 9) firmoire_retained.magic = 0;
    registry_load(1);

    switch (boot) {
    case 1: install(0); break;
    case 2: start(INIT_ERROR); break;                 /* one trial start lost */
    case 3: start(OK); module_confirm(MODULE_ID_MBEDTLS); break;
    case 4: start(INIT_ERROR); break;                 /* transient error, proven module */
    case 5: start(OK); module_confirm(MODULE_ID_MBEDTLS); break;
    case 6: case 7: start(CRASH); break;
    case 8: kprintf("test: usable=%d\n", start(OK)); break; /* skipped, no reset loop */
    case 9:                                           /* "power cycle": tried again */
        kprintf("test: usable=%d\n", start(OK));
        module_confirm(MODULE_ID_MBEDTLS);
        install(1);
        break;
    case 10: case 11: start(OK); break;               /* v2 starts but is never confirmed */
    case 12:
        start(OK);                                    /* back to v1 */
        module_confirm(MODULE_ID_MBEDTLS);
        install(1);
        module_forget_bad(MODULE_ID_MBEDTLS);
        install(1);
        break;
    case 13:
        kprintf("test: usable=%d\n", start(OK));
        module_confirm(MODULE_ID_MBEDTLS);
        board_exit(true);
    default: board_exit(false);
    }
    board_reset();
}
